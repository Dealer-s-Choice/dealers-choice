#!/bin/bash
# Phased sanitizer soak of the Dealer's Choice server: verifies the server
# survives sustained play, bot churn, and the 0-player showdown path, with
# ASan/UBSan armed to abort on the first violation.
#
# The bots act after 0.3 s and the pause after a hand is short, so many hands fit
# in a minute. The bots must not act at once (--bot-delay 0): a hand would be over
# in a fraction of a second, and bots that are killed would leave between hands.
#
# Phase 1: BOTS bots play for P1_MIN minutes.
# Phase 2: the same for P2_MIN minutes, killing one bot in the middle of a hand
#          about every 20 s and having an admin (add_bot.py) add another.
# Phase 3: kill all bots at once in the middle of a hand, P3_ROUNDS times (the
#          0-player path).
#
# Quick bots change the timing, so a long soak also plays at normal speed: a
# second server with its own BOTS bots runs for NORMAL_MIN minutes at the same
# time. NORMAL_MIN=0 leaves it out.
#
# Exits 1 with a stack-trace report if a server ever dies, a sanitizer fires or
# no hand is finished or started when one should be; exits 0 if every phase passes.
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
NORMAL_PORT="${NORMAL_PORT:-$((DC_PORT - 1))}"   # DC_PORT + 1 is where the ports of meson test begin
export DC_PASSWORD="${DC_PASSWORD:-blippy}"
BOTS="${BOTS:-3}"
P1_MIN="${P1_MIN:-5}"; P2_MIN="${P2_MIN:-5}"; NORMAL_MIN="${NORMAL_MIN:-5}"
P3_ROUNDS="${P3_ROUNDS:-5}"
SRVLOG="${SRVLOG:-/tmp/dc_soak_server.log}"   # the normal-speed server logs to $SRVLOG.normal
LOG="${LOG:-/tmp/dc_soak.log}"

# stdbuf preloads a library ahead of GCC's shared ASan runtime, which then refuses
# to start unless verify_asan_link_order=0.
export ASAN_OPTIONS="${ASAN_OPTIONS:-halt_on_error=1:abort_on_error=1:print_stacktrace=1:detect_leaks=0:verify_asan_link_order=0}"
export UBSAN_OPTIONS="${UBSAN_OPTIONS:-halt_on_error=1:abort_on_error=1:print_stacktrace=1}"
: > "$LOG"
say(){ echo "$(date '+%H:%M:%S') $*" >> "$LOG"; }
bot_pids(){ pgrep -P "$SRV"; }
add_bots(){ python3 "$DC_REPO/scripts/add_bot.py" "$PORT" "$1" >> "$LOG" 2>&1 || say "could not add bots"; }
FAST_CONF=$(mktemp)
cleanup(){
  # shellcheck disable=SC2046 # one argument for each process
  kill $(jobs -p) 2>/dev/null
  rm -f "$FAST_CONF"
}
trap cleanup EXIT
trap 'exit 130' INT TERM
# A crash report from the server or a bot. glibc prints "Assertion `x' failed."
CRASH="AddressSanitizer|UndefinedBehaviorSanitizer|runtime error:|heap-use-after|stack-buffer|assertion .*failed|filc safety error"
check_server(){
  if ! kill -0 "$SRV" 2>/dev/null; then
    say "ANOMALY: server ($SRV) DIED"
    grep -iE "$CRASH|SUMMARY:|abort" "$SRVLOG" | tail -25 >> "$LOG"
    tail -30 "$SRVLOG" >> "$LOG"; return 1
  fi
  if grep -qiE "$CRASH" "$SRVLOG" 2>/dev/null; then
    say "ANOMALY: sanitizer/assert report"
    grep -iE "$CRASH|SUMMARY:" "$SRVLOG" | tail -20 >> "$LOG"; return 1
  fi
  return 0
}
abort(){ say "ABORTED"; exit 1; }
soak(){ # minutes [churn]
  local secs=$(( $1 * 60 )) t=0 victim
  while [ $t -lt $secs ]; do
    check_server || abort; sleep 20; t=$((t+20))
    if [ "${2:-}" = churn ]; then
      wait_mid_hand
      victim=$(bot_pids | shuf -n 1)
      [ -n "$victim" ] && kill "$victim" && say "killed bot $victim" && add_bots 1
    fi
  done
}

start_server(){ # port log [option...]
  PORT=$1; SRVLOG=$2; shift 2
  say "launching sanitized server (port $PORT, build $DC_BUILD) $*"
  DEALERSCHOICE_DATADIR="$DC_REPO/data" stdbuf -oL -eL "$DC_BUILD/dealers-choice-server" --port "$PORT" --bots "$BOTS" --verbose --disable-publish --disable-lan-discovery "$@" > "$SRVLOG" 2>&1 &
  SRV=$!
  sleep 3
  kill -0 "$SRV" 2>/dev/null || { say "server failed to start"; exit 1; }
  [ "$(bot_pids | wc -l)" -gt 0 ] || { say "no bots started"; exit 1; }
  say "server up (PID $SRV)"
}
hands(){ grep -c "Coins after the hand" "$SRVLOG"; }
need_hands(){ [ "$(hands)" -gt 0 ] || { say "no hand was finished"; abort; }; }

# Return just after the first action of a hand, so with three or more bots the
# hand is still being played.
wait_mid_hand(){
  for _ in $(seq 600); do
    awk '/Coins after the hand/ {n = 0} /Received action/ {n++} END {exit n != 1}' "$SRVLOG" && return
    sleep 0.1
  done
  say "no hand started in 60 s"; abort
}

normal_speed(){
  say "=== NORMAL SPEED: $BOTS bots, $NORMAL_MIN min ==="
  soak "$NORMAL_MIN"; check_server || abort; need_hands; say "normal speed OK, $(hands) hands"
}

# No long pause after a hand.
sed 's/^end_of_game_timeout = .*/end_of_game_timeout = 1/' "$DC_REPO/data/server.conf" > "$FAST_CONF"

FAST_LOG=$SRVLOG   # start_server changes SRVLOG
if [ "$NORMAL_MIN" -gt 0 ]; then
  start_server "$NORMAL_PORT" "$FAST_LOG.normal"
  # A subshell, so it keeps this SRV and SRVLOG when they change below.
  normal_speed & NORMAL=$!
fi

start_server "$DC_PORT" "$FAST_LOG" --bot-delay 300 --conf "$FAST_CONF"

say "=== PHASE 1: $BOTS bots, $P1_MIN min ==="
soak "$P1_MIN"; check_server || abort; say "phase 1 OK, $(hands) hands"

say "=== PHASE 2: bots leave and others join, $P2_MIN min ==="
soak "$P2_MIN" churn; check_server || abort; say "phase 2 OK, $(hands) hands so far"
need_hands

say "=== PHASE 3: force 0-player path x$P3_ROUNDS ==="
for r in $(seq 1 "$P3_ROUNDS"); do
  [ "$r" -gt 1 ] && add_bots "$BOTS"
  wait_mid_hand
  [ "$(bot_pids | wc -l)" -gt 0 ] || { say "round $r: no bots to kill"; abort; }
  # shellcheck disable=SC2046 # one argument for each process
  kill $(bot_pids) 2>/dev/null
  say "round $r: killed all bots in the middle of a hand"
  sleep 3
  check_server || { say "server died on 0-path round $r"; exit 1; }
  say "round $r: server survived"
done

if [ "$NORMAL_MIN" -gt 0 ]; then
  wait "$NORMAL" || { say "FAILED at normal speed"; exit 1; }
fi
say "DONE: all phases passed"
exit 0
