#!/bin/bash
# Play real hands with the graphical client on Wayland, in hidden windows: nothing
# opens on your desktop, and it works from an X11 desktop too.
#
# Needs weston, with its headless backend, GL renderer and weston-screenshooter.
# On Arch they are all in the package "weston"; other systems may split them up.
#
# Starts a server with two bots and one client for each screen size, each client
# in its own headless Weston. The clients never act, so the server plays for them
# when their time runs out. Plays for two minutes; PLAY_S=30 is enough to see that it
# starts and joins.
#
# Fails if a client cannot start on Wayland, is not in the last finished hand,
# crashes, reports a sanitizer error or does not close when asked.
# It does not test the mouse, the keyboard or fullscreen, and it cannot tell if the
# picture is right: look at the screenshots. See tests/README.md.
#
# Usage: scripts/wayland-test.sh [build directory]     (default: _build_asan)
#    or: meson test -C <build directory> --benchmark wayland
# Exit status: 0 passed, 1 failed, 2 nothing to test, 77 skipped (no weston).
# Overridable via env (defaults shown):
PLAY_S="${PLAY_S:-120}"
GAME_TYPE="${GAME_TYPE:-}"           # a number from dealers-choice-server --list-games; default: any
DC_PORT="${DC_PORT:-22770}"
SIZES="${SIZES:-1920x1080 1280x1024}"
OUT_DIR="${OUT_DIR:-}"               # default: a new directory in ${TMPDIR:-/tmp}

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="$(realpath -m "${1:-$REPO/_build_asan}")"

missing=
for tool in weston weston-screenshooter; do
  command -v "$tool" >/dev/null || missing="$missing $tool"
done
if [ -n "$missing" ]; then
  echo "Not found:$missing. Install weston (on some systems in more than one package)." >&2
  exit 77   # meson reports this as skipped
fi
for bin in dealers-choice dealers-choice-server; do
  if [ ! -x "$BUILD/$bin" ]; then
    echo "$BUILD/$bin not found. Build it, or give another build directory." >&2
    exit 2
  fi
done

OUT_DIR="${OUT_DIR:-$(mktemp -d "${TMPDIR:-/tmp}/dc-wayland.XXXXXX")}"
rm -f "$OUT_DIR"/shot-*/*.png "$OUT_DIR"/client-*.log   # from an earlier run
mkdir -p "$OUT_DIR" && OUT_DIR="$(cd "$OUT_DIR" && pwd)" || exit 2
[ -n "${XDG_RUNTIME_DIR:-}" ] || { XDG_RUNTIME_DIR=$(mktemp -d); export XDG_RUNTIME_DIR; }

export DEALERSCHOICE_DATADIR="$REPO/data"
# Added to what is set, because meson sets its own. Leaks are off: the libraries that
# draw the title bar leak at exit (issue 10). The link order check would reject stdbuf.
export ASAN_OPTIONS="${ASAN_OPTIONS:-halt_on_error=1:abort_on_error=1:print_stacktrace=1}:detect_leaks=0:verify_asan_link_order=0"
export UBSAN_OPTIONS="${UBSAN_OPTIONS:-halt_on_error=1:abort_on_error=1:print_stacktrace=1}"
CRASH="AddressSanitizer|UndefinedBehaviorSanitizer|ThreadSanitizer|runtime error:|assertion .*failed|filc safety error"

failed=0
fail(){ echo "FAIL: $*"; failed=1; }
cleanup(){
  # shellcheck disable=SC2046 # one argument for each process
  kill $(jobs -p) 2>/dev/null
  wait 2>/dev/null
}
trap cleanup EXIT
trap 'exit 130' INT TERM

sed -e 's/^end_of_game_timeout = .*/end_of_game_timeout = 2/' \
    -e 's/^action_timeout = .*/action_timeout = 2/' \
    -e 's/^dealer_timeout = .*/dealer_timeout = 2/' \
    -e 's/^action_timeout_max = .*/action_timeout_max = 255/' \
    "$REPO/data/server.conf" > "$OUT_DIR/server.conf"
stdbuf -oL -eL "$BUILD/dealers-choice-server" --port "$DC_PORT" --bots 2 --bot-delay 300 \
  --verbose --disable-publish --disable-lan-discovery \
  ${GAME_TYPE:+--game-type "$GAME_TYPE"} --conf "$OUT_DIR/server.conf" > "$OUT_DIR/server.log" 2>&1 &
SERVER=$!

declare -A WESTON CLIENT
for size in $SIZES; do
  weston --backend=headless --renderer=gl --debug --idle-time=0 --no-config \
    --socket="dc-test-$$-$size" --width="${size%x*}" --height="${size#*x}" \
    > "$OUT_DIR/weston-$size.log" 2>&1 &
  WESTON[$size]=$!
done
sleep 3
kill -0 "$SERVER" 2>/dev/null || { tail -5 "$OUT_DIR/server.log"; echo "FAIL: the server did not start"; exit 1; }

for size in $SIZES; do
  socket="$XDG_RUNTIME_DIR/dc-test-$$-$size"
  for _ in $(seq 150); do   # up to 30 s
    if [ -S "$socket" ] || ! kill -0 "${WESTON[$size]}" 2>/dev/null; then break; fi
    sleep 0.2
  done
  if [ ! -S "$socket" ]; then
    tail -5 "$OUT_DIR/weston-$size.log"; fail "$size: weston did not start"; continue
  fi
  mkdir -p "$OUT_DIR/config-$size/dealers-choice"
  printf 'nick = W%s\nhost = 127.0.0.1\nport = %s\n' "$size" "$DC_PORT" \
    > "$OUT_DIR/config-$size/dealers-choice/player.conf"
  # Naming the driver makes SDL fail instead of using X11.
  env -u DISPLAY XDG_CONFIG_HOME="$OUT_DIR/config-$size" WAYLAND_DISPLAY="dc-test-$$-$size" \
    SDL_VIDEODRIVER=wayland SDL_VIDEO_DRIVER=wayland \
    "$BUILD/dealers-choice" --auto-connect --verbose --disable-audio --disable-registry-browser \
    > "$OUT_DIR/client-$size.log" 2>&1 &
  CLIENT[$size]=$!
done

sleep "$PLAY_S"

# The line names everyone at the table. The bots play on without a lost client.
in_last_hand(){ grep "Coins after the hand" "$OUT_DIR/server.log" | tail -1 | grep -q "W$1 "; }
# A slow hand may still be the first one with the clients in it.
extra=60
for size in "${!CLIENT[@]}"; do
  while [ "$extra" -gt 0 ] && ! in_last_hand "$size" && kill -0 "${CLIENT[$size]}" 2>/dev/null; do
    sleep 1; extra=$((extra - 1))
  done
done

for size in "${!CLIENT[@]}"; do
  pid=${CLIENT[$size]}
  if ! kill -0 "$pid" 2>/dev/null; then
    tail -5 "$OUT_DIR/client-$size.log"; fail "$size: the client ended early"; continue
  fi
  mkdir -p "$OUT_DIR/shot-$size"
  (cd "$OUT_DIR/shot-$size" && WAYLAND_DISPLAY="dc-test-$$-$size" timeout 10 weston-screenshooter) \
    > "$OUT_DIR/shot-$size.log" 2>&1
  [ -n "$(ls "$OUT_DIR/shot-$size")" ] || fail "$size: no screenshot"
  in_last_hand "$size" || fail "$size: the client was not in the last finished hand"
  kill "$pid"   # SDL turns this into a request to close the window
  for _ in $(seq 50); do kill -0 "$pid" 2>/dev/null || break; sleep 0.2; done
  if kill -0 "$pid" 2>/dev/null; then
    kill -KILL "$pid"; fail "$size: the client did not close in 10 s"
  else
    wait "$pid"; rc=$?
    [ "$rc" -eq 0 ] || fail "$size: the client exited with status $rc"
  fi
done

kill -0 "$SERVER" 2>/dev/null || fail "the server ended early"
hands=$(grep -c "Coins after the hand" "$OUT_DIR/server.log")
# GTK, which can draw the title bar, and its libraries log harmless complaints, such
# as that a hidden screen has no keyboard.
grep -iE "$CRASH" "$OUT_DIR"/server.log "$OUT_DIR"/client-*.log | grep -vE -e "-(CRITICAL|WARNING) \*\*" \
  && fail "crash or sanitizer report"

echo "Hands finished: $hands. Logs and screenshots: $OUT_DIR"
[ "$failed" -eq 0 ] && echo "PASS: ${SIZES} on Wayland"
exit "$failed"
