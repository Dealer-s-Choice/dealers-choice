#!/bin/bash
# Phased sanitizer soak of the Dealer's Choice server: verifies the server
# survives sustained play, bot churn, and the 0-player showdown path, with
# ASan/UBSan armed to abort on the first violation.
#
# Phase 1: BOTS bots play for P1_MIN minutes.
# Phase 2: the same for P2_MIN minutes, killing one bot about every 20 s and
#          having an admin (add_bot.py) add another.
# Phase 3: kill all bots at once, P3_ROUNDS times (the 0-player path).
# Phase 4: stop.  Exits 1 with a stack-trace report if the server ever dies
# or a sanitizer fires; exits 0 if every phase passes.
#
# The bots are child processes of the server and write to its log, so a sanitizer
# report from a bot fails the soak too.
#
# Build the binaries first, e.g.:
#   CC=clang CFLAGS=-fno-sanitize-recover=all meson setup _build_asan \
#       -Db_sanitize=address,undefined -Db_lundef=false -Dgen_protobuf=true
#   meson compile -C _build_asan
#
# Overridable via env (defaults shown). DC_REPO defaults to this repo (resolved
# from the script's own location); set it to a worktree to soak that build.
DC_REPO="${DC_REPO:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"
DC_BUILD="${DC_BUILD:-$DC_REPO/_build_asan}"
DC_PORT="${DC_PORT:-22777}"
export DC_PASSWORD="${DC_PASSWORD:-blippy}"
BOTS="${BOTS:-3}"
P1_MIN="${P1_MIN:-15}"; P2_MIN="${P2_MIN:-10}"
P3_ROUNDS="${P3_ROUNDS:-5}"
SRVLOG="${SRVLOG:-/tmp/dc_soak_server.log}"
LOG="${LOG:-/tmp/dc_soak.log}"

# stdbuf preloads a library ahead of GCC's shared ASan runtime, which then refuses
# to start unless verify_asan_link_order=0.
export ASAN_OPTIONS="${ASAN_OPTIONS:-halt_on_error=1:abort_on_error=1:print_stacktrace=1:detect_leaks=0:verify_asan_link_order=0}"
export UBSAN_OPTIONS="${UBSAN_OPTIONS:-halt_on_error=1:abort_on_error=1:print_stacktrace=1}"
: > "$LOG"
say(){ echo "$(date '+%H:%M:%S') $*" >> "$LOG"; }
bot_pids(){ pgrep -P "$SRV"; }
add_bots(){ python3 "$DC_REPO/scripts/add_bot.py" "$DC_PORT" "$1" >> "$LOG" 2>&1 || say "could not add bots"; }
cleanup(){ [ -n "${SRV:-}" ] && kill "$SRV" 2>/dev/null; }
trap cleanup EXIT
trap 'exit 130' INT TERM
check_server(){
  if ! kill -0 "$SRV" 2>/dev/null; then
    say "ANOMALY: server ($SRV) DIED"
    grep -iE "AddressSanitizer|Undefined|runtime error:|SUMMARY:|assertion|abort" "$SRVLOG" | tail -25 >> "$LOG"
    tail -30 "$SRVLOG" >> "$LOG"; return 1
  fi
  if grep -qiE "AddressSanitizer|UndefinedBehaviorSanitizer|runtime error:|heap-use-after|stack-buffer|assertion failed" "$SRVLOG" 2>/dev/null; then
    say "ANOMALY: sanitizer/assert report"
    grep -iE "AddressSanitizer|Undefined|runtime error:|SUMMARY:|assertion" "$SRVLOG" | tail -20 >> "$LOG"; return 1
  fi
  return 0
}
abort(){ say "ABORTED"; exit 1; }
soak(){ # minutes [churn]
  local secs=$(( $1 * 60 )) t=0 victim
  while [ $t -lt $secs ]; do
    check_server || abort; sleep 20; t=$((t+20))
    if [ "${2:-}" = churn ]; then
      victim=$(bot_pids | shuf -n 1)
      [ -n "$victim" ] && kill "$victim" && say "killed bot $victim" && add_bots 1
    fi
  done
}

say "launching sanitized server (port $DC_PORT, build $DC_BUILD)"
DEALERSCHOICE_DATADIR="$DC_REPO/data" stdbuf -oL -eL "$DC_BUILD/dealers-choice-server" --port "$DC_PORT" --bots "$BOTS" --verbose --disable-publish > "$SRVLOG" 2>&1 &
SRV=$!
sleep 3
kill -0 "$SRV" 2>/dev/null || { say "server failed to start"; exit 1; }
say "server up (PID $SRV)"

[ "$(bot_pids | wc -l)" -gt 0 ] || { say "no bots started"; exit 1; }

say "=== PHASE 1: $BOTS bots, $P1_MIN min ==="
soak "$P1_MIN"; check_server || abort; say "phase 1 OK"

say "=== PHASE 2: bots leave and others join, $P2_MIN min ==="
soak "$P2_MIN" churn; check_server || abort; say "phase 2 OK"

say "=== PHASE 3: force 0-player path x$P3_ROUNDS ==="
for r in $(seq 1 "$P3_ROUNDS"); do
  [ "$r" -gt 1 ] && add_bots "$BOTS"
  sleep 15   # let a hand get going
  [ "$(bot_pids | wc -l)" -gt 0 ] || { say "round $r: no bots to kill"; abort; }
  # shellcheck disable=SC2046 # one argument for each process
  kill $(bot_pids) 2>/dev/null
  say "round $r: killed all bots"
  sleep 3
  check_server || { say "server died on 0-path round $r"; exit 1; }
  say "round $r: server survived"
done

say "=== PHASE 4: stop tests ==="
kill "$SRV" 2>/dev/null
say "DONE: all phases passed, server stopped clean"
exit 0
