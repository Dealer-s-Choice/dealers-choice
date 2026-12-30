#!/usr/bin/env python3
"""Disconnect a player in the moment between the dealer choosing a game and the
deal, and require that the server still deals to the players who are left.

usage: disconnect_at_deal.py dealer|other

The server waits about a second there for the lobby's traffic to stop. A player
who left in that second used to hang it for good: the wait never ended, and
if that player was the dealer, neither did collecting the ante.
"""

import os
import re
import signal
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

    # The bots write to the log too, and leave just after the server does. Until
    # then, Windows does not let us delete it.
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        log = os.path.join(tmp, "server.log")
        server = start_server(build_root, port, ["--bots", "3", "--debug", "--log-file", log])
        try:
            wait_for(log, "slot 2 taken", JOIN_TIMEOUT_S)
            # Bots start one after the other, so they are in the order of their seats.
            with open(log, encoding="utf-8", errors="replace") as f:
                pids = re.findall(r"Started Bot\d+ \(process (\d+)\)", f.read())

            chosen = wait_for(log, "Dealer selected game", CHOOSE_TIMEOUT_S)
            # Windows has no SIGKILL; os.kill ends the process there with SIGTERM.
            os.kill(int(pids[victim]), getattr(signal, "SIGKILL", signal.SIGTERM))
            # The first prompt comes after the ante and the deal.
            prompt = wait_for(log, "sent action-prompt", DEAL_TIMEOUT_S, chosen)
            gone = wait_for(log, f"Client {victim} disconnected", DEAL_TIMEOUT_S, chosen)
            if gone > prompt:
                sys.exit("FAIL: the player left after the deal, so this run tested nothing")
        finally:
            cleanup(server)

    print("the hand started without the player who left")

if __name__ == "__main__":
    main()
