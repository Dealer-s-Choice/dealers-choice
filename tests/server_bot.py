#!/usr/bin/env python3
"""Run dealers-choice-server with two dealers-choice-bot players and require
that a hand is dealt to both.

The evidence is the server's --log-game-results file: it lists the players when
a hand starts, so both nicks there mean both bots passed the password handshake,
joined, and that one of them dealt. A "connected" log line would not do; the
server prints it before authentication. Bots wait 4-10 s before dealing.
"""

import os
import subprocess
import sys
import tempfile
import time

from game_logic import cleanup, start_server

NICKS = ("SmokeBot1", "SmokeBot2")
DEAL_TIMEOUT_S = 120

def wait_for_deal(results, procs):
    deadline = time.monotonic() + DEAL_TIMEOUT_S
    while time.monotonic() < deadline:
        for name, proc in procs.items():
            if proc.poll() is not None:
                return f"{name} exited early with code {proc.returncode}"
        if os.path.exists(results):
            with open(results, encoding="utf-8", errors="replace") as f:
                text = f.read()
            if all(f"{nick}: " in text for nick in NICKS):
                return None
        time.sleep(0.5)
    return f"no hand dealt to both bots within {DEAL_TIMEOUT_S} s"

def main():
    build_root = os.environ["MESON_BUILD_ROOT"]
    port = int(os.environ["DC_PORT"])
    # The server only accepts bots when it has a password.
    password = {"DC_PASSWORD": "smoke-test"}

    with tempfile.TemporaryDirectory() as tmp:
        results = os.path.join(tmp, "results.md")
        procs = {
            "server": start_server(build_root, port, ["--log-game-results", results], password)
        }
        try:
            for nick in NICKS:
                procs[nick] = subprocess.Popen(
                    [os.path.join(build_root, "dealers-choice-bot"),
                     "--port", str(port), "--nick", nick],
                    stdout=sys.stderr,
                    stderr=sys.stderr,
                    env=dict(os.environ, **password),
                )
            error = wait_for_deal(results, procs)
        finally:
            for proc in reversed(list(procs.values())):
                cleanup(proc)

    if error:
        sys.exit(f"FAIL: {error}")
    print("both bots were dealt a hand")

if __name__ == "__main__":
    main()
