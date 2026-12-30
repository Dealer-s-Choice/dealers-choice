# Fil-C archive

One archive for Linux x86_64 with the client, the server and the data, built
with [Fil-C](https://fil-c.org), a memory-safe C compiler. The
`.github/workflows/filc.yml` workflow makes it for each snapshot and release.

Fil-C has its own ABI, so every library must be built with it, and the programs
are linked statically. That is why this build has its own copies of X11, SDL2
and libpulse.

- `build-deps.sh` builds those libraries. It takes several minutes; CI keeps the
  result.
- `build-archive.sh` builds the game and packs it.
- `README-archive.md` is the README inside the archive.
- `patches/`:
  - `pulseaudio-17.0-filc-static.patch` comes from
    [filnix](https://github.com/mbrock/filnix) and
    [Fil-C](https://github.com/pizlonator/fil-c), with changes for a static
    client library.
  - `miniaudio-pointer-atomics.patch` keeps pointers as pointers. Fil-C stops the
    program when a pointer was stored as an integer.

To build it on your own computer:

```sh
mkdir -p _filc/deps
docker run --rm -it -v "$PWD:/src" -w /src \
  ghcr.io/dealer-s-choice/build_env:build-env-filc sh -c '
    apt-get update && apt-get install -y gettext patch &&
    packaging/filc/build-deps.sh /src/_filc/deps /tmp/deps &&
    git config --global --add safe.directory /src &&
    packaging/filc/build-archive.sh /src/_filc/deps /src/_filc/work'
```

libpulse and libsndfile are under the LGPL. A program that contains them must
come with their licenses, their source code, and what a user needs to build the
program again with changed versions. `build-archive.sh` puts all of that into the
archive, so keep those lines when you change it.
