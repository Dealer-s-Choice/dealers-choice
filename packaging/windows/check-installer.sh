#!/usr/bin/env bash
# Install the Windows installer, and check that it has the programs and data that
# `meson install` puts in <meson-destdir>, and that the programs start.
# Run this from an MSYS2 shell on Windows.
# Usage: bash packaging/windows/check-installer.sh <setup.exe> <meson-destdir>

set -euo pipefail

SETUP="${1:?Usage: $0 <setup.exe> <meson-destdir>}"
BUILT="${2:?Usage: $0 <setup.exe> <meson-destdir>}"

# Internet-facing, and left out of the installer on purpose.
NOT_SHIPPED="dealers-choice-registry.exe"

app=$(mktemp -d)
bin=$(dirname "$(find "$BUILT" -name dealers-choice.exe -print -quit)")
data=$(dirname "$(find "$BUILT" -name layout.conf -print -quit)")
failed=0

fail() {
  echo "FAIL: $*" >&2
  failed=1
}

# A program of an older version, which an upgrade must remove.
touch "$app/dealers-choice-bot.exe"

MSYS2_ARG_CONV_EXCL='*' timeout 300 "$(realpath "$SETUP")" \
  /VERYSILENT /SUPPRESSMSGBOXES /NORESTART "/DIR=$(cygpath -w "$app")"

programs() { find "$1" -maxdepth 1 -name '*.exe' ! -name 'unins*' -printf '%f\n' | sort; }
diff <(programs "$bin" | grep -vxF "$NOT_SHIPPED") <(programs "$app") ||
  fail "installed programs differ from the ones meson installs"

diff -r -x locale "$data" "$app/data" || fail "installed data differs from what meson installs"

locale=$(find "$BUILT" -type d -path '*/share/locale' -print -quit)
diff -r "$locale" "$app/data/locale" || fail "installed translations differ from what meson installs"

for file in LICENSE miniaudio-LICENSE SDL2_image/LICENSE.txt; do
  [ -s "$app/licenses/$file" ] || fail "licenses/$file is missing"
done

# Only the system's DLLs on the PATH, as on a player's computer. A program that
# lacks a DLL can open a message box and wait, hence the timeout.
for name in $(programs "$app"); do
  timeout 60 env PATH="$(cygpath -S):$(cygpath -W)" "$app/$name" --version ||
    fail "$name does not start"
done

[ "$failed" = 0 ] && echo "Installer OK"
exit "$failed"
