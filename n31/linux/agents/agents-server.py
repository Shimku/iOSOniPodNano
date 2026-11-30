#!/usr/bin/env python3
"""A small HTTP/JSON status server for the iPod nano Agents tile.

LAN only (bind a local address). A shared token lives in a file you
create; this script never invents or prints a default token. It reads a
JSON status file you point it at. A POST /stop is accepted only for an
entry with can_stop true, and only sends SIGTERM to that entry's pid if
the pid is still that process. No shell, no arbitrary commands.

Examples of a status file (a JSON list):

  [
    {"id": "build", "name": "Sailfish build", "status": "running",
     "pid": 1234, "can_stop": true, "note": "t1-off"},
    {"id": "notes", "name": "inbox", "status": "idle", "can_stop": false}
  ]

Usage:
  python3 agents-server.py --status ~/agents-status.json \\
      --token-file ~/agents-token.txt --bind 192.168.7.1 --port 8741

Create the token file yourself (one line, for example
`openssl rand -hex 16 > ~/agents-token.txt`) and put the same token in
the iPod's iOS/agents-token.txt (read-only for Linux). Put iOS/agents.conf
on the iPod with a line: url http://192.168.7.1:8741
"""
from __future__ import annotations

import argparse
import json
import os
import signal
import sys
from http.server import BaseHTTPRequestHandler, HTTPServer


def load_token(path: str) -> str:
    try:
        with open(path, encoding="utf-8") as f:
            tok = f.read().strip()
    except OSError as e:
        sys.exit("agents-server: cannot read token file %s: %s" % (path, e))
    if not tok or len(tok) < 8:
        sys.exit("agents-server: token must be at least 8 characters")
    return tok


def load_status(path: str):
    try:
        with open(path, encoding="utf-8") as f:
            data = json.load(f)
    except FileNotFoundError:
        return []
    except (OSError, json.JSONDecodeError) as e:
        raise RuntimeError("cannot read status file: %s" % e)
    if not isinstance(data, list):
        raise RuntimeError("status file must be a JSON list")
    out = []
    for item in data:
        if not isinstance(item, dict):
            continue
        rec = {
            "id": str(item.get("id") or item.get("name") or ""),
            "name": str(item.get("name") or item.get("id") or ""),
            "status": str(item.get("status") or "unknown"),
            "note": str(item.get("note") or ""),
            "can_stop": bool(item.get("can_stop")),
        }
        if "pid" in item:
            try:
                rec["pid"] = int(item["pid"])
            except (TypeError, ValueError):
                pass
        if rec["id"] or rec["name"]:
            out.append(rec)
    return out


def still_that_pid(pid: int) -> bool:
    try:
        os.kill(pid, 0)
        return True
    except OSError:
        return False


def make_handler(token: str, status_path: str):
    class Handler(BaseHTTPRequestHandler):
        server_version = "ipod-agents/1"

        def log_message(self, fmt, *args):
            sys.stderr.write("agents-server: " + (fmt % args) + "\n")

        def _token_ok(self) -> bool:
            got = self.headers.get("Authorization", "")
            if got.lower().startswith("bearer "):
                got = got[7:].strip()
            if not got:
                # also accept ?token= for a first check, still required
                from urllib.parse import urlparse, parse_qs
                q = parse_qs(urlparse(self.path).query)
                got = (q.get("token") or [""])[0]
            return got == token

        def _deny(self, code=401, msg="unauthorized"):
            body = json.dumps({"error": msg}).encode()
            self.send_response(code)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def _ok(self, obj, code=200):
            body = json.dumps(obj).encode()
            self.send_response(code)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            path = self.path.split("?", 1)[0]
            if path != "/status":
                return self._deny(404, "not found")
            if not self._token_ok():
                return self._deny()
            try:
                data = load_status(status_path)
            except RuntimeError as e:
                return self._deny(500, str(e))
            self._ok(data)

        def do_POST(self):
            path = self.path.split("?", 1)[0]
            if path != "/stop":
                return self._deny(404, "not found")
            if not self._token_ok():
                return self._deny()
            n = int(self.headers.get("Content-Length") or 0)
            raw = self.rfile.read(n) if n else b"{}"
            try:
                req = json.loads(raw.decode() or "{}")
            except json.JSONDecodeError:
                return self._deny(400, "bad json")
            ident = str(req.get("id") or "")
            if not ident:
                return self._deny(400, "missing id")
            try:
                data = load_status(status_path)
            except RuntimeError as e:
                return self._deny(500, str(e))
            item = next((x for x in data if x.get("id") == ident), None)
            if not item:
                return self._deny(404, "unknown id")
            if not item.get("can_stop"):
                return self._deny(403, "this entry cannot be stopped")
            pid = item.get("pid")
            if not pid:
                return self._deny(400, "no pid for this entry")
            if not still_that_pid(pid):
                return self._deny(409, "pid is not running")
            os.kill(pid, signal.SIGTERM)
            self._ok({"id": ident, "pid": pid, "stopped": True})

        def do_HEAD(self):
            self.do_GET()

    return Handler


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--status", required=True, help="JSON status file")
    ap.add_argument("--token-file", required=True, help="file holding the shared token")
    ap.add_argument("--bind", default="127.0.0.1",
                    help="address to bind (default 127.0.0.1; use the USB ethernet address for the iPod)")
    ap.add_argument("--port", type=int, default=8741)
    args = ap.parse_args()
    token = load_token(args.token_file)
    httpd = HTTPServer((args.bind, args.port), make_handler(token, args.status))
    print("agents-server: listening on http://%s:%d  status=%s" % (args.bind, args.port, args.status),
          flush=True)
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        print("agents-server: stopped")


if __name__ == "__main__":
    main()
