# Building

You can see how it's built and which dependencies are needed by looking at
[the
workflows](https://github.com/Dealer-s-Choice/dealers_choice/tree/trunk/.github/workflows)
or the
[Dockerfile](https://github.com/Dealer-s-Choice/dealers_choice/blob/trunk/docker/Dockerfile)
that builds on Alpine Linux. There is also a [script that installs
dependencies](https://github.com/Dealer-s-Choice/dealers_choice/blob/trunk/scripts/install_ubuntu_deps.sh)
on Ubuntu Linux. The FreeBSD and OpenBSD dependencies are listed in
[bsd.yml](https://github.com/Dealer-s-Choice/dealers_choice/blob/trunk/.github/workflows/bsd.yml).

[Meson](https://mesonbuild.com/) is used for the build system.

```sh
meson setup _build
cd _build
ninja
```

To see various options that can be used for configuring and building, in the
build directory, use:

    meson configure

To build only the server, without the game client, use
`-Dgui=false`. SDL2 is not needed for this build:

    meson setup _build -Dgui=false

Periodically the build may break if changes were made to the subprojects. You
can update them by using:

    meson subprojects update

while in the repo root directory. If you encounter an error when updating,
it's usually simplest to remove the subproject directory associated with the
error (e.g. canfigger) and re-run `ninja` or `meson compile` in
the build directory.

## Flatpak

To build and install the Flatpak package, you need `flatpak-builder`. Run this
in a copy of the repository:

```sh
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak-builder --user --install --install-deps-from=flathub --force-clean _build_flatpak packaging/flatpak/io.github.dealer_s_choice.dealers-choice.yml
```
