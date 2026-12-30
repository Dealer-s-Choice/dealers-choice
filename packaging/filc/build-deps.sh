#!/bin/sh
# Build the static libraries the client needs with Fil-C: X11, SDL2, and
# libpulse for sound. Runs in the image from docker/Dockerfile-build-env_filc,
# which already has the libraries that the server needs. Also needs `patch`.
#
# usage: build-deps.sh PREFIX WORKDIR
#
# PREFIX gets the libraries, and the licenses and sources that go into the
# archive (PREFIX/legal). WORKDIR is for downloads and building.
set -eux

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
P=$1 W=$2
rm -rf "$W/src"
mkdir -p "$P/legal" "$W/dl" "$W/src" "$W/build"

# libsodium and protobuf-c are in the image already. They are here for their
# licenses, so keep the versions the same as in the Dockerfile.
X=https://xorg.freedesktop.org/archive/individual
G=https://github.com/libsdl-org
while read -r sum url; do
  f=$W/dl/${url##*/}
  [ -f "$f" ] || curl -fsSL --retry 5 --retry-all-errors -o "$f" "$url"
  echo "$sum  $f" | sha256sum -c -
  tar -xf "$f" -C "$W/src" --no-same-owner
done <<EOT
372225fd40815b8423547f5d890c5debc72e88b91088fbfb13158c20495ccb59 $X/proto/xorgproto-2024.1.tar.xz
faafea166bf2451a173d9d593352940ec6404145c5d1da5c213423ce4d359e92 $X/lib/xtrans-1.6.0.tar.xz
74d0e4dfa3d39ad8939e99bda37f5967aba528211076828464d2777d477fc0fb $X/lib/libXau-1.0.12.tar.xz
bbc78c46217174655c2b32b138ad119f3ac15f50808b4d0b3a2677a4b1afc950 $X/lib/libX11-1.8.14.tar.xz
6c643c7035cdacf67afd68f25d01b90ef889d546c9fcd7c0adf7c2cf91e3a32d $X/lib/libXext-1.3.7.tar.xz
2c1bacd2110f4799f74de6ebb714b94cf6f80fb112316b1219480fd22562148c $X/xcb/xcb-proto-1.17.0.tar.xz
599ebf9996710fea71622e6e184f3a8ad5b43d0e5fa8c4e407123c88a59a6d55 $X/xcb/libxcb-1.17.0.tar.xz
5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165 $G/SDL/releases/download/release-2.32.10/SDL2-2.32.10.tar.gz
0b2bf1e7b6568adbdbc9bb924643f79d9dedafe061fa1ed687d1d9ac4e453bfd $G/SDL_ttf/releases/download/release-2.24.0/SDL2_ttf-2.24.0.tar.gz
393f5efb50536ec13ca4f4affb69cc9966d3c3f969e6c5e701faddf9f9785381 $G/SDL_image/releases/download/release-2.8.12/SDL2_image-2.8.12.tar.gz
3799ca9924d3125038880367bf1468e53a1b7e3686a934f098b7e1d286cdb80e https://github.com/libsndfile/libsndfile/releases/download/1.2.2/libsndfile-1.2.2.tar.xz
053794d6671a3e397d849e478a80b82a63cb9d8ca296bd35b73317bb5ceb87b5 https://www.freedesktop.org/software/pulseaudio/releases/pulseaudio-17.0.tar.xz
adbdd8f16149e81ac6078a03aca6fc03b592b89ef7b5ed83841c086191be3349 https://github.com/jedisct1/libsodium/releases/download/1.0.22-RELEASE/libsodium-1.0.22.tar.gz
e2c86271873a79c92b58fef7ebf8de1aa0df4738347a8bd5d4e65a80a16d0d24 https://github.com/protobuf-c/protobuf-c/releases/download/v1.5.2/protobuf-c-1.5.2.tar.gz
EOT

export CC=filc CFLAGS="-O2 -g"
export PKG_CONFIG_LIBDIR="$P/lib/pkgconfig:$P/share/pkgconfig:/opt/filc-deps/lib/pkgconfig"

# autoconf NAME CONFIGURE_ARGS...
autoconf() {
  name=$1
  shift
  rm -rf "$W/build/$name"
  mkdir "$W/build/$name"
  (
    cd "$W/build/$name"
    "$W/src/$name/configure" --prefix="$P" --disable-shared --enable-static "$@"
    make -j"$(nproc)"
    make install DESTDIR="$W/out"
  )
  # libX11 also installs files outside the prefix, which are left in $W/out.
  cp -a "$W/out$P/." "$P/"
  rm -rf "$W/out"
}

# --- X11 ---
# libX11 wants a preprocessor that reads standard input.
printf '#!/bin/sh\nexec filc -E -x c "$@" -\n' > "$W/rawcpp"
chmod +x "$W/rawcpp"
export RAWCPP="$W/rawcpp"
autoconf xorgproto-2024.1
autoconf xtrans-1.6.0
autoconf xcb-proto-1.17.0
autoconf libXau-1.0.12
autoconf libxcb-1.17.0 --disable-devel-docs --without-doxygen
# The program keeps the path to its locale data. Without that data SDL sets no
# window title, so use the folder where the player's system has it.
autoconf libX11-1.8.14 --datadir=/usr/share --disable-loadable-xcursor \
  --disable-loadable-i18n --disable-specs --without-xmlto --without-fop \
  --disable-malloc0returnsnull --with-keysymdefdir="$P/include/X11"
autoconf libXext-1.3.7 --disable-specs --without-xmlto --without-fop \
  --disable-malloc0returnsnull

# --- SDL2 ---
export LIBS="-lXext -lX11 -lxcb -lXau" LDFLAGS="-L$P/lib"
# Fil-C has no vfork; SDL uses it only to run xdg-open. A static program cannot
# load libraries, so configure must not find dlopen.
CFLAGS="$CFLAGS -Dvfork=fork -DDYNAPI_NEEDS_DLOPEN" \
  ac_cv_lib_c_dlopen=no ac_cv_lib_dl_dlopen=no \
  autoconf SDL2-2.32.10 \
  --disable-assembly --disable-cpuinfo --disable-audio --disable-loadso \
  --disable-hidapi --disable-joystick --disable-haptic --disable-sensor \
  --disable-libudev --disable-dbus --disable-ime --disable-ibus \
  --disable-fcitx --disable-video-opengl --disable-video-opengles \
  --disable-video-vulkan --disable-video-wayland --disable-video-kmsdrm \
  --enable-video-x11 --disable-x11-shared --x-includes="$P/include" \
  --x-libraries="$P/lib" --disable-video-x11-xcursor \
  --disable-video-x11-xinput --disable-video-x11-xfixes \
  --disable-video-x11-xrandr --disable-video-x11-scrnsaver
# A static link needs every X11 library named.
sed -i 's/^\(Libs:.*-lSDL2\).*/\1 -lXext -lX11 -lxcb -lXau -lm -lpthread/' \
  "$P/lib/pkgconfig/sdl2.pc"
autoconf SDL2_ttf-2.24.0 --with-sdl-prefix="$P" --disable-harfbuzz \
  --enable-freetype-builtin --disable-sdltest
autoconf SDL2_image-2.8.12 --with-sdl-prefix="$P" --enable-stb-image \
  --disable-avif --disable-jxl --disable-webp --disable-tif --disable-sdltest
unset LIBS LDFLAGS

# --- Sound ---
autoconf libsndfile-1.2.2 --disable-external-libs --disable-mpeg \
  --disable-alsa --disable-sqlite --disable-full-suite --disable-octave
patch -d "$W/src/pulseaudio-17.0" -p1 < "$HERE/patches/pulseaudio-17.0-filc-static.patch"
# sysconfdir: read the player's own /etc/pulse/client.conf.
meson setup "$W/build/pulse" "$W/src/pulseaudio-17.0" --prefix="$P" \
  --libdir=lib --sysconfdir=/etc --buildtype=debugoptimized \
  -Ddefault_library=static -Dprefer_static=true -Dauto_features=disabled \
  -Ddaemon=false -Dclient=true -Dtests=false -Dman=false -Ddoxygen=false \
  -Ddatabase=simple -Dbashcompletiondir=no -Dzshcompletiondir=no
ninja -C "$W/build/pulse"
DESTDIR="$W/out" ninja -C "$W/build/pulse" install
cp -a "$W/out$P/." "$P/"
rm -rf "$W/out"

# --- What the licenses ask for ---
L=$P/legal/licenses
mkdir -p "$L" "$P/legal/sources"
for d in "$W"/src/*/; do
  n=$(basename "$d")
  for f in "$d"COPYING* "$d"LICENSE* "$d"LGPL "$d"GPL; do
    if [ -f "$f" ]; then
      mkdir -p "$L/$n"
      cp "$f" "$L/$n/"
    fi
  done
done
cp "$W/src/SDL2_ttf-2.24.0/external/freetype/docs/FTL.TXT" "$L/SDL2_ttf-2.24.0/freetype-FTL.TXT"
# These two are under the LGPL: their sources go into the archive.
cp "$W/dl/libsndfile-1.2.2.tar.xz" "$W/dl/pulseaudio-17.0.tar.xz" "$P/legal/sources/"
