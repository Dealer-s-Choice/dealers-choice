#!/usr/bin/env python3
"""Run dealers-choice-server with two bots and require that a hand is dealt to
both.

The evidence is the server's --log-game-results file: it lists the players when
a hand starts, so both nicks there mean that both bots joined and that one of
them dealt. --bot-delay 0 keeps the test short.
"""

import os
import sys
import tempfile
import time

from game_logic import cleanup, start_server

NICKS = ("Bot1", "Bot2")
DEAL_TIMEOUT_S = 120

def wait_for_deal(results, server):
    deadline = time.monotonic() + DEAL_TIMEOUT_S
    while time.monotonic() < deadline:
        if server.poll() is not None:
            return f"the server exited early with code {server.returncode}"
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

    with tempfile.TemporaryDirectory() as tmp:
        results = os.path.join(tmp, "results.md")
        server = start_server(build_root, port, ["--bots", "2", "--bot-delay", "0",
                                                  "--log-game-results", results])
        try:
            error = wait_for_deal(results, server)
        finally:
            cleanup(server)

    if error:
        sys.exit(f"FAIL: {error}")
    print("both bots were dealt a hand")

if __name__ == "__main__":
    main()
