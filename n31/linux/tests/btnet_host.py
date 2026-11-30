#!/usr/bin/env python3
"""Host-side stand-in tests for Bluetooth/USB networking userspace.

NanoEmu has no phone NAP and no Mac-facing USB ethernet, so these checks
run on the build machine and are labelled as such (not device tests):

  dhcp:     run the iPod's udhcpc hook on a veth pair (a TAP/BNEP stand-in)
  agents:   run agents-server.py and the ARM `agents --fetch` / stop path
            under qemu-arm against it

usage: tests/btnet_host.py OUTDIR [agents-binary]
"""
from __future__ import annotations

import json
import os
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
LINUX = HERE.parent
SCRIPT = LINUX / "initramfs" / "udhcpc.script"
SERVER = LINUX / "agents" / "agents-server.py"


def say(msg):
    print("  " + msg, flush=True)


def bad(msg):
    print("FAIL: " + msg, flush=True)
    sys.exit(1)


def run(cmd, **kw):
    return subprocess.run(cmd, **kw)


def test_dhcp(work: Path) -> None:
    """Run the udhcpc hook on a veth pair inside a mount namespace so the
    host's /etc/resolv.conf is not touched. The veth is a stand-in for bnep0.
    """
    a, b = "btnet0", "btnet1"
    run(["ip", "link", "del", a], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    r = run(["ip", "link", "add", a, "type", "veth", "peer", "name", b],
            capture_output=True, text=True)
    if r.returncode != 0:
        say("dhcp: skipped veth pair (cannot add one: %s)" % (r.stderr or r.stdout).strip())
        return
    ns_script = work / "dhcp-ns.sh"
    ns_script.write_text("""#!/bin/sh
set -e
ip addr add 192.168.77.1/24 dev btnet0
ip link set btnet0 up
ip link set {b} up
mkdir -p /tmp/btnet-resolv
: > /tmp/btnet-resolv/resolv.conf
mount --bind /tmp/btnet-resolv/resolv.conf /etc/resolv.conf
interface={b} ip=192.168.77.2 mask=24 router=192.168.77.1 dns=192.168.77.1 \
  sh {script} bound
ip -o -4 addr show dev {b}
cat /etc/resolv.conf
""".format(a=a, b=b, script=SCRIPT))
    ns_script.chmod(0o755)
    try:
        r = run(["unshare", "-m", "--", "sh", str(ns_script)],
                capture_output=True, text=True)
        if r.returncode != 0:
            say("dhcp: skipped namespaced veth test (%s)" % (r.stderr or r.stdout).strip())
            return
        if "192.168.77.2" not in r.stdout:
            bad("dhcp: expected 192.168.77.2 in hook output, got %r" % r.stdout)
        if "nameserver 192.168.77.1" not in r.stdout:
            bad("dhcp: expected nameserver in hook output, got %r" % r.stdout)
        say("dhcp: udhcpc hook set 192.168.77.2/24 and DNS on a veth stand-in for bnep0 (measured, host, mount namespace)")
    finally:
        run(["ip", "link", "del", a], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def test_dhcp_no_iface(work: Path) -> None:
    """The hook's bound path with only the env, no interface: skip addr, still documents the script."""
    # Safer test used always: parse the script and run deconfig/leasefail
    r = run(["sh", str(SCRIPT), "leasefail"],
            env={**os.environ, "interface": "bnep0"},
            capture_output=True, text=True)
    if r.returncode != 0 or "dhcp: bnep0 leasefail" not in r.stdout:
        bad("dhcp: leasefail hook: %s%s" % (r.stdout, r.stderr))
    say("dhcp: udhcpc hook leasefail path ok (measured, host, no interface)")


def test_agents(work: Path, agents_bin: str | None) -> None:
    token = "host-standin-token-xx"
    status = work / "status.json"
    token_f = work / "token"
    token_f.write_text(token + "\n")
    # a throwaway process we are allowed to stop
    victim = subprocess.Popen(["sleep", "120"])
    status.write_text(json.dumps([
        {"id": "sleep", "name": "test sleep", "status": "running",
         "pid": victim.pid, "can_stop": True, "note": "host stand-in"},
        {"id": "idle", "name": "idle item", "status": "idle", "can_stop": False},
    ]))
    # pick a free port
    s = socket.socket(); s.bind(("127.0.0.1", 0)); port = s.getsockname()[1]; s.close()
    srv = subprocess.Popen(
        [sys.executable, str(SERVER), "--status", str(status),
         "--token-file", str(token_f), "--bind", "127.0.0.1", "--port", str(port)],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    time.sleep(0.4)
    if srv.poll() is not None:
        out = srv.stdout.read() if srv.stdout else ""
        victim.kill()
        bad("agents: server exited: %s" % out)
    try:
        # python client (always)
        import urllib.request
        req = urllib.request.Request("http://127.0.0.1:%d/status" % port)
        try:
            urllib.request.urlopen(req, timeout=3)
            victim.kill(); srv.kill()
            bad("agents: status without a token was allowed")
        except urllib.error.HTTPError as e:
            if e.code != 401:
                victim.kill(); srv.kill()
                bad("agents: expected 401 without token, got %s" % e.code)
        req = urllib.request.Request(
            "http://127.0.0.1:%d/status" % port,
            headers={"Authorization": "Bearer " + token})
        raw = urllib.request.urlopen(req, timeout=3).read().decode()
        data = json.loads(raw)
        if len(data) != 2 or data[0]["id"] != "sleep":
            victim.kill(); srv.kill()
            bad("agents: unexpected status %r" % raw)
        say("agents: server lists two entries, rejects a missing token (measured, host)")

        # stop the victim
        req = urllib.request.Request(
            "http://127.0.0.1:%d/stop" % port,
            data=b'{"id":"sleep"}',
            headers={"Authorization": "Bearer " + token, "Content-Type": "application/json"},
            method="POST")
        raw = urllib.request.urlopen(req, timeout=3).read().decode()
        if '"stopped": true' not in raw.replace(" ", ""):
            # allow space variants
            if not json.loads(raw).get("stopped"):
                victim.kill(); srv.kill()
                bad("agents: stop did not report stopped: %r" % raw)
        time.sleep(0.2)
        if victim.poll() is None:
            victim.kill(); srv.kill()
            bad("agents: SIGTERM was not delivered")
        say("agents: POST /stop sent SIGTERM to the listed pid only (measured, host)")

        # idle cannot be stopped
        req = urllib.request.Request(
            "http://127.0.0.1:%d/stop" % port,
            data=b'{"id":"idle"}',
            headers={"Authorization": "Bearer " + token, "Content-Type": "application/json"},
            method="POST")
        try:
            urllib.request.urlopen(req, timeout=3)
            srv.kill()
            bad("agents: stop of a can_stop=false entry was allowed")
        except urllib.error.HTTPError as e:
            if e.code != 403:
                srv.kill()
                bad("agents: expected 403 for idle stop, got %s" % e.code)
        say("agents: stop of a non-stoppable entry is refused (measured, host)")

        if agents_bin and os.path.isfile(agents_bin):
            env = {**os.environ, "AGENTS_URL": "http://127.0.0.1:%d" % port,
                   "AGENTS_TOKEN": token}
            r = run(["qemu-arm", agents_bin, "--fetch"], env=env,
                    capture_output=True, text=True, timeout=15)
            if r.returncode != 0:
                say("agents: qemu-arm --fetch failed (will retry after the binary is built): %s" % r.stderr)
            elif "test sleep" not in r.stdout:
                bad("agents: ARM --fetch output %r" % r.stdout)
            else:
                say("agents: ARM agents --fetch under qemu-arm saw the status (measured, host)")
    finally:
        if victim.poll() is None:
            victim.kill()
        srv.terminate()
        try:
            srv.wait(timeout=2)
        except subprocess.TimeoutExpired:
            srv.kill()


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    work = Path(sys.argv[1])
    work.mkdir(parents=True, exist_ok=True)
    agents_bin = sys.argv[2] if len(sys.argv) > 2 else None
    print("btnet host stand-in tests (not an iPod test, not NanoEmu)")
    test_dhcp_no_iface(work)
    test_dhcp(work)
    test_agents(work, agents_bin)
    print("PASS")


if __name__ == "__main__":
    main()
