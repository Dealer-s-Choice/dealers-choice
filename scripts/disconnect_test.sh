#!/usr/bin/env bash
# Run a 4-bot game session and randomly kill one bot every 60-120s
# to exercise the server's disconnect handling, and have an admin (add_bot.py)
# add another.
#
# Usage:
#   scripts/disconnect_test.sh [duration_seconds] [output_dir]
#
# Default duration: 3600s (1 hour wall clock).
#
# Output files in <out>/:
#   server.conf          mirror of data/server.conf with short end-of-game
#                        timeout
#   server.log           server and bot stdout/stderr (includes "Started
#                        BotN" and "Client N disconnected")
#   hands.jsonl          server's --log-hands output
#   disconnect_events    one line per killed bot (time, process id)
#   game_results.md      existing markdown game log

set -euo pipefail

. "$(dirname "$0")/_harness_common.sh"

DURATION="${1:-3600}"
dc_locate_binaries

OUT_DIR="${2:-$REPO_ROOT/disconnect_session.$(date +%Y%m%d_%H%M%S)}"
mkdir -p "$OUT_DIR"
PORT="${DC_PORT:-23456}"

dc_write_server_conf "$OUT_DIR/server.conf" "$PORT"

export DC_PASSWORD="${DC_PASSWORD:-disc-test-pw}"
dc_export_runtime_env "$OUT_DIR"

NUM_BOTS=4

cleanup() {
  local rc=$?
  [[ -n "${SERVER_PID:-}" ]] && kill "$SERVER_PID" 2>/dev/null || true
  wait 2>/dev/null || true
  exit "$rc"
}
trap cleanup EXIT INT TERM

echo "Starting server on port $PORT (out: $OUT_DIR), running ${DURATION}s" >&2
"$SERVER" \
  --conf "$OUT_DIR/server.conf" \
  --bots "$NUM_BOTS" \
  --disable-publish \
  --log-hands "$OUT_DIR/hands.jsonl" \
  --log-game-results "$OUT_DIR/game_results.md" \
  >"$OUT_DIR/server.log" 2>&1 &
SERVER_PID=$!

END_TS=$(($(date +%s) + DURATION))
NEXT_DISCONNECT=$(($(date +%s) + RANDOM % 61 + 60))   # first 60-120 s

while [[ $(date +%s) -lt $END_TS ]]; do
  now=$(date +%s)
  if [[ $now -ge $NEXT_DISCONNECT ]]; then
    victim="$(pgrep -P "$SERVER_PID" | shuf -n 1 || true)"
    if [[ -n "$victim" ]]; then
      echo "$(date +%H:%M:%S) killed bot process $victim" >>"$OUT_DIR/disconnect_events"
      kill "$victim" 2>/dev/null || true
      # Without the preloaded libraries, which are for the server.
      env -u LD_PRELOAD python3 "$REPO_ROOT/scripts/add_bot.py" "$PORT" 1 || true
    fi
    NEXT_DISCONNECT=$((now + RANDOM % 61 + 60))
  fi
  sleep 5
done

echo "Stopping" >&2
kill "$SERVER_PID" 2>/dev/null || true
wait 2>/dev/null || true
trap - EXIT
SERVER_PID=

hands=0
[[ -f "$OUT_DIR/hands.jsonl" ]] && hands=$(wc -l <"$OUT_DIR/hands.jsonl")
echo "Logged $hands hand(s) → $OUT_DIR/hands.jsonl" >&2
echo "$OUT_DIR"
