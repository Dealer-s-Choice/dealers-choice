#!/bin/sh
# Build the client and server with Fil-C, and pack them with the data. Runs in
# the image from docker/Dockerfile-build-env_filc, after build-deps.sh. Also
# needs `patch`, and msgfmt (gettext) for the translations.
#
# usage: [VERSION=v1.2.3] build-archive.sh PREFIX WORKDIR
#
# PREFIX is the one given to build-deps.sh. The archive goes into WORKDIR/out.
set -eux

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
SOURCE_ROOT=$(CDPATH= cd -- "$HERE/../.." && pwd)
P=$1 W=$2
VERSION=${VERSION:-snapshot}
COMMIT=${COMMIT:-$(git -C "$SOURCE_ROOT" rev-parse HEAD)}
NAME=dealers-choice-$VERSION-linux-x86_64-filc
STAGE=$W/$NAME

command -v msgfmt # without it, meson leaves the translations out
rm -rf "$W/miniaudio" "$W/build-dc" "$W/dest" "$STAGE" "$W/out"
mkdir -p "$W/miniaudio" "$STAGE" "$W/out"

# miniaudio normally loads libpulse when it starts, which a static program
# cannot do, so link it. The defines change struct layouts: whoever includes the
# header needs them too.
cp -R "$SOURCE_ROOT/subprojects/miniaudio/." "$W/miniaudio/"
patch -d "$W/miniaudio" -p1 < "$HERE/patches/miniaudio-pointer-atomics.patch"
DEFS='-DMA_NO_RUNTIME_LINKING -DMA_ENABLE_ONLY_SPECIFIC_BACKENDS -DMA_ENABLE_PULSEAUDIO -DMA_ENABLE_NULL'
(
  cd "$W/miniaudio"
  # shellcheck disable=SC2086
  filc -O2 -g $DEFS -I. -Iminiaudio -I"$P/include" -c miniaudio.c -o miniaudio.o
  ar rcs libminiaudio.a miniaudio.o
  mkdir include
  cp -R miniaudio include/
)
MA_VERSION=$(sed -n "s/^project('miniaudio'.*version: '\([^']*\)'.*/\1/p" "$W/miniaudio/meson.build")
cat > "$W/miniaudio/miniaudio.pc" <<EOT
Name: miniaudio
Description: miniaudio with PulseAudio linked in
Version: $MA_VERSION
Cflags: -I$W/miniaudio/include $DEFS
Libs: -L$W/miniaudio -L$P/lib -L$P/lib/pulseaudio -lminiaudio -lpulse -lpulsecommon-17.0 -lsndfile -lm -pthread
EOT

export CC=filc
export PKG_CONFIG_LIBDIR="$W/miniaudio:$P/lib/pkgconfig:/opt/filc-deps/lib/pkgconfig"
meson setup "$W/build-dc" "$SOURCE_ROOT" --prefix=/usr \
  --buildtype=debugoptimized -Dstrip=true -Dprefer_static=true \
  -Dc_link_args=-static
meson compile -C "$W/build-dc"
meson test --no-stdsplit -C "$W/build-dc"
meson install -C "$W/build-dc" --skip-subprojects --destdir "$W/dest"

mv "$W/dest/usr/bin/dealers-choice" "$W/dest/usr/bin/dealers-choice-server" "$STAGE/"
mv "$W/dest/usr/share/dealers-choice" "$STAGE/data"
mv "$W/dest/usr/share/locale" "$STAGE/data/locale"
cp "$SOURCE_ROOT/LICENSE" "$SOURCE_ROOT/ChangeLog" "$STAGE/"
{
  cat "$HERE/README-archive.md"
  echo "<https://github.com/Dealer-s-Choice/dealers-choice/tree/$COMMIT>"
} > "$STAGE/README.md"

cp -R "$P/legal/licenses" "$P/legal/sources" "$STAGE/"
cp "$SOURCE_ROOT"/licenses/* "$STAGE/licenses/"
mkdir "$STAGE/licenses/fil-c"
cp /opt/filc/*LICENSE.txt "$STAGE/licenses/fil-c/"
cp -R "$HERE" "$STAGE/sources/build"
cp "$SOURCE_ROOT/docker/Dockerfile-build-env_filc" "$STAGE/sources/build/"

# The programs must not need anything from the system they were built on.
for prog in dealers-choice dealers-choice-server; do
  if readelf -l "$STAGE/$prog" | grep INTERP; then
    echo "$prog is not static"
    exit 1
  fi
  (cd / && env -u DEALERSCHOICE_DATADIR "$STAGE/$prog" --version)
done

chmod -R a+rX "$STAGE"
tar -C "$W" --owner=0 --group=0 --sort=name -cJf "$W/out/$NAME.tar.xz" "$NAME"
cd "$W/out"
sha256sum "$NAME.tar.xz" > "$NAME.tar.xz.sha256sum"
ls -l
