#!/usr/bin/env python3
"""Join a running server as an admin, ask for bots, and leave.

  DC_PASSWORD=... scripts/add_bot.py PORT [COUNT]

For test scripts that remove bots: the server adds none by itself after it has
started. The admin needs a seat too while it asks, so at most 4 bots fit. The
server must have the same DC_PASSWORD. Exits 1 if it cannot join.
"""
import hashlib
import os
import re
import socket
import struct
import sys
import time

NONCE_SIZE = 32
SERVER_ID_SIZE = 4
TOKEN_SIZE = 32
MSG_ADD_BOT = 0x0015
STAY_S = 2  # leaving at once could discard a request the server has not read


def protocol_version():
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../src/net/net.h")
    with open(path, encoding="utf-8") as f:
        return int(re.search(r"GAME_PROTOCOL_VERSION (\d+)", f.read())[1])


def recv_exactly(sock, n):
    data = b""
    while len(data) < n:
        part = sock.recv(n - len(data))
        if not part:
            raise OSError("the server closed the connection")
        data += part
    return data


def expect_ok(sock):
    reply = recv_exactly(sock, 1)[0]
    if reply != 0:
        raise OSError(f"the server refused to let us join (reply {reply})")


def main():
    port = int(sys.argv[1])
    count = int(sys.argv[2]) if len(sys.argv) > 2 else 1
    password = os.environ["DC_PASSWORD"].encode()

    with socket.create_connection(("127.0.0.1", port), timeout=20) as sock:
        sock.sendall(struct.pack(">8sHB", b"DCPROTO", protocol_version(), 0))
        expect_ok(sock)
        recv_exactly(sock, SERVER_ID_SIZE)
        sock.sendall(bytes(TOKEN_SIZE))
        expect_ok(sock)
        recv_exactly(sock, TOKEN_SIZE)
        nonce = recv_exactly(sock, NONCE_SIZE)
        sock.sendall(hashlib.sha256(password + nonce).digest())
        nick = b"admin"
        sock.sendall(struct.pack(">H", len(nick)) + nick)
        for _ in range(count):
            sock.sendall(struct.pack(">IH", 2, MSG_ADD_BOT))
        end = time.monotonic() + STAY_S
        sock.settimeout(0.2)
        while time.monotonic() < end:
            try:
                if not sock.recv(65536):
                    raise OSError("the server closed the connection")
            except socket.timeout:
                pass
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except OSError as e:
        print(f"add_bot.py: {e}", file=sys.stderr)
        sys.exit(1)
