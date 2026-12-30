#!/usr/bin/env bash
# Collect runtime DLLs needed by dealers-choice.exe from the MSYS2 installation,
# and the license files of each one (in <dest-dir>/licenses).
# Run this from the repository root inside an MSYS2 shell after building.
# Usage: bash packaging/windows/collect-dlls.sh <exe> <dest-dir>

set -euo pipefail

EXE="${1:?Usage: $0 <exe> <dest-dir>}"
DEST="${2:?Usage: $0 <exe> <dest-dir>}"

mkdir -p "$DEST"
DEST_ABS=$(cd "$DEST" && pwd -P)

# The license files of the package a DLL comes from.
copy_licenses() {
  local pkg files name
  mkdir -p "$DEST/licenses"
  if pkg=$(pacman -Qqo "$1" 2>/dev/null); then
    # Where to find the source, for the libraries whose license asks for it.
    pacman -Q "$pkg" >> "$DEST/licenses/MSYS2-packages.txt"
    files=$(pacman -Qql "$pkg" | grep '/share/licenses/.*[^/]$' || true)
  else
    # Not from a package: CI builds its own SDL2_image.
    name=$(basename "$1" .dll)
    files=$(find "$MINGW_PREFIX/share/licenses/$name" -type f 2>/dev/null || true)
  fi
  if [ -z "$files" ]; then
    echo "No license file found for $1" >&2
    return 1
  fi
  while read -r file; do
    name=${file##*/share/licenses/}
    mkdir -p "$DEST/licenses/$(dirname "$name")"
    cp "$file" "$DEST/licenses/$name"
  done <<< "$files"
}

# ldd prints lines like:
#   libSDL2-2.0-0.dll => /ucrt64/bin/libSDL2-2.0-0.dll (0x...)
# We keep only DLLs that live inside the MSYS2 tree (not C:/Windows/...).
# Read from a process substitution rather than piping into the loop: with
# pipefail, a pipeline whose grep matches nothing exits 1, so the old form would
# fail the staging step the moment a build stopped needing any DLL (e.g. after
# static-linking). Zero DLLs is a valid result.
# Skip anything ldd resolved out of $DEST itself. Windows searches the exe's own
# directory first, so once one exe's DLLs are staged, ldd on the next exe in that
# same directory reports the staged copies -- and cp would be asked to copy a
# file onto itself, which is an error under `set -e`. Skipping also makes the
# script idempotent, so re-running it on an already-staged tree is a no-op.
while read -r dll; do
  if [ -f "$dll" ]; then
    if [ "$(cd "$(dirname "$dll")" && pwd -P)" = "$DEST_ABS" ]; then
      echo "Skipping (already staged): $dll"
      continue
    fi
    echo "Copying: $dll"
    cp "$dll" "$DEST/"
    copy_licenses "$dll"
  fi
done < <(ldd "$EXE" | grep -i '=> /' | grep -v '/c/[Ww]indows' | awk '{print $3}')

# MSYS2's SDL2.dll is sdl2-compat, which opens SDL3.dll while it runs, so ldd
# does not list it.
if grep -q 'SDL3\.dll' "$DEST/SDL2.dll" 2>/dev/null && [ ! -f "$DEST/SDL3.dll" ]; then
  sdl3="$MINGW_PREFIX/bin/SDL3.dll"
  echo "Copying: $sdl3"
  cp "$sdl3" "$DEST/"
  copy_licenses "$sdl3"
  bash "$0" "$sdl3" "$DEST"
fi
