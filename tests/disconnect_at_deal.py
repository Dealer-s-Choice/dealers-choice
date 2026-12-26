#!/usr/bin/env python3
"""Disconnect a player in the moment between the dealer choosing a game and the
deal, and require that the server still deals to the players who are left.

usage: disconnect_at_deal.py dealer|other

The server waits about a second there for the lobby's traffic to stop. A player
who left in that second used to hang it for good: the wait never ended, and
if that player was the dealer, neither did collecting the ante.
"""

import os
import subprocess
import sys
import tempfile
import time

from game_logic import cleanup, start_server

JOIN_TIMEOUT_S = 30
CHOOSE_TIMEOUT_S = 60  # bots wait 4-10 s before choosing a game
DEAL_TIMEOUT_S = 30

def wait_for(log, text, timeout_s, start=0):
    """Wait for text in the log after offset start. Returns the offset after it."""
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        if os.path.exists(log):
            with open(log, encoding="utf-8", errors="replace") as f:
                content = f.read()
            pos = content.find(text, start)
            if pos != -1:
                return pos + len(text)
        time.sleep(0.05)
    sys.exit(f"FAIL: no '{text}' in the server log within {timeout_s} s")

def main():
    build_root = os.environ["MESON_BUILD_ROOT"]
    port = int(os.environ["DC_PORT"])
    # The first bot to join is the first dealer.
    victim = {"dealer": 0, "other": 1}[sys.argv[1]]
    # The server only accepts bots when it has a password.
    password = {"DC_PASSWORD": "smoke-test"}

    with tempfile.TemporaryDirectory() as tmp:
        log = os.path.join(tmp, "server.log")
        procs = [start_server(build_root, port, ["--debug", "--log-file", log], password)]
        try:
            bots = []
            for i in range(3):
                bots.append(
                    subprocess.Popen(
                        [os.path.join(build_root, "dealers-choice-bot"),
                         "--port", str(port), "--nick", f"Bot{i}"],
                        stdout=sys.stderr,
                        stderr=sys.stderr,
                        env=dict(os.environ, **password),
                    )
                )
                procs.append(bots[-1])
                wait_for(log, f"slot {i} taken", JOIN_TIMEOUT_S)

            chosen = wait_for(log, "Dealer selected game", CHOOSE_TIMEOUT_S)
            bots[victim].kill()
            # The first prompt comes after the ante and the deal.
            prompt = wait_for(log, "sent action-prompt", DEAL_TIMEOUT_S, chosen)
            gone = wait_for(log, f"Client {victim} disconnected", DEAL_TIMEOUT_S, chosen)
            if gone > prompt:
                sys.exit("FAIL: the player left after the deal, so this run tested nothing")
        finally:
            for proc in reversed(procs):
                cleanup(proc)

    print("the hand started without the player who left")

if __name__ == "__main__":
    main()
