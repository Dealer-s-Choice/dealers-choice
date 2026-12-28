#!/usr/bin/env python3

import subprocess
import sys
import os
import time

def cleanup(server_proc):
    print("Cleaning up server...")
    try:
        server_proc.terminate()
        server_proc.wait(timeout=3)
    except Exception:
        server_proc.kill()

def start_server(build_root, port, extra_args=(), extra_env=None):
    # Launch the server, then wait briefly for it to start.
    # A TCP probe connection is not used because the server would accept it as
    # a real client slot.  The test binary retries connections internally if
    # the server is not yet ready within this window.
    # --disable-publish: tests point DEALERSCHOICE_DATADIR at the source data/,
    # so the server reads data/common.conf directly. That template lists no
    # registry today, but the flag keeps a test server from announcing anywhere
    # if someone uncomments one locally. The old DC_DISABLE_PUBLISH env is gone;
    # this flag is the only opt-out, and it is deliberately undocumented.
    server_binary = os.path.join(build_root, "dealers-choice-server")
    server_cmd = [server_binary, "--port", str(port), "--disable-publish", *extra_args]
    # Opt-in network-health logging (slow-send / ping-spike / recv-wait), e.g.
    # in CI, so an intermittent failure leaves diagnostics in the test log.
    if os.environ.get("DC_VERBOSE"):
        server_cmd.append("--verbose")

    server_proc = subprocess.Popen(
        server_cmd,
        stdout=sys.stderr,
        stderr=sys.stderr,
        env=dict(os.environ, **(extra_env or {})),
    )
    time.sleep(1)
    return server_proc

def main():
    if len(sys.argv) != 2 and sys.argv[2:] != ["normal"]:
        print(f"Usage: {sys.argv[0]} <test_binary_name> [normal]", file=sys.stderr)
        print("normal: do not start the server in test mode", file=sys.stderr)
        sys.exit(1)

    build_root = os.environ.get("MESON_BUILD_ROOT")
    test_root = os.environ.get("MESON_BUILD_TEST_ROOT")

    if not build_root or not test_root:
        print("Error: MESON_BUILD_ROOT and MESON_BUILD_TEST_ROOT must be set in the environment.", file=sys.stderr)
        sys.exit(1)

    test_binary = os.path.join(test_root, sys.argv[1])

    port = int(os.environ.get("DC_PORT", "22777"))

    test_mode = {} if len(sys.argv) == 3 else {"DC_TEST": "1"}
    server_proc = start_server(build_root, port, extra_env=test_mode)

    try:
        result = subprocess.run([test_binary], stdout=sys.stdout, stderr=sys.stderr)
        exit_code = result.returncode
    finally:
        cleanup(server_proc)

    sys.exit(exit_code)

if __name__ == "__main__":
    main()
