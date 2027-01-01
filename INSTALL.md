# Installing

- [Linux](#linux)
  - [AppImage](#appimage)
  - [Debian and Ubuntu](#debian-and-ubuntu)
  - [Flatpak](#flatpak)
  - [Fil-C archive](#fil-c-archive)
- [Windows](#windows)
- [macOS](#macos)

To build the game from source, see [BUILD.md](BUILD.md).

## Linux

### AppImage

Download the AppImage from the [Releases page](https://github.com/Dealer-s-Choice/dealers-choice/releases/latest),
or install it with [AppMan](https://github.com/ivan-hc/AM). It also contains the
server. To run the server:

```sh
./dealers_choice-*.AppImage dealers-choice-server
```

### Debian and Ubuntu

There are packages for Debian 13, Ubuntu 24.04 and Ubuntu 26.04, for 64-bit PCs and
64-bit ARM. They come from a [package repository on the openSUSE Build
Service](https://build.opensuse.org/project/show/home:andy5995:packages). Add it
once, and `apt` also installs new versions of the game with your other updates.
On other versions of Debian or Ubuntu, use the [AppImage](#appimage) or the
[Flatpak](#flatpak).

First choose your system. For Ubuntu, use `xUbuntu_24.04` or `xUbuntu_26.04` in
place of `Debian_13`:

```sh
SYSTEM=Debian_13
```

Then, in the same terminal:

```sh
URL=https://download.opensuse.org/repositories/home:/andy5995:/packages/$SYSTEM
sudo apt install curl gpg
sudo install -d /etc/apt/keyrings
curl -fsSL $URL/Release.key | gpg --dearmor | sudo tee /etc/apt/keyrings/andy5995.gpg > /dev/null
echo "deb [signed-by=/etc/apt/keyrings/andy5995.gpg] $URL/ /" | sudo tee /etc/apt/sources.list.d/andy5995.list
sudo apt update
sudo apt install dealers-choice
```

This installs the game and the server. For a computer that only runs the server,
install `dealers-choice-server` instead of `dealers-choice` in the last command.

### Flatpak

The [Releases
page](https://github.com/Dealer-s-Choice/dealers-choice/releases/latest) has a
`.flatpak` file for 64-bit PCs (`x86_64`) and for 64-bit ARM (`aarch64`). To
install it:

```sh
flatpak install --user ./dealers-choice-*.flatpak
```

Flatpak then gets the libraries that the game needs from
[Flathub](https://flathub.org/). The game itself is not on Flathub, so
`flatpak update` does not update it. For a new version, install the new file.

Start the game from the menu of your desktop, or with the first command. The
second command starts a server:

```sh
flatpak run io.github.dealer_s_choice.dealers-choice
flatpak run --command=dealers-choice-server io.github.dealer_s_choice.dealers-choice
```

To build the package yourself, see [BUILD.md](BUILD.md#flatpak).

### Fil-C archive

For 64-bit PCs, the [Releases
page](https://github.com/Dealer-s-Choice/dealers-choice/releases/latest) has an
archive (`dealers-choice-*-linux-x86_64-filc.tar.xz`) with the client and the
server, built with [Fil-C](https://fil-c.org), a memory-safe C compiler.
Dealer's Choice offers this build as an experiment. Unpack it and run
`./dealers-choice`. The client draws without the graphics card, so it uses more
of the processor than the AppImage.

## Windows

Download the installer (`setup.exe`) from the [Releases page](https://github.com/Dealer-s-Choice/dealers-choice/releases/latest).

## macOS

Install it with [Homebrew](https://brew.sh/):

```sh
brew tap dealer-s-choice/dealers_choice https://github.com/Dealer-s-Choice/dealers_choice
brew trust dealer-s-choice/dealers_choice
brew install dealers-choice
```

Homebrew does not load formulas from a third-party tap until you mark the tap
as trusted. That is what the `brew trust` line does.
