[![Linux](https://github.com/Dealer-s-Choice/dealers_choice/actions/workflows/linux.yml/badge.svg)](https://github.com/Dealer-s-Choice/dealers_choice/actions/workflows/linux.yml)
[![MacOS](https://github.com/Dealer-s-Choice/dealers_choice/actions/workflows/macos.yml/badge.svg)](https://github.com/Dealer-s-Choice/dealers_choice/actions/workflows/macos.yml)
[![msys2](https://github.com/Dealer-s-Choice/dealers_choice/actions/workflows/msys2.yml/badge.svg)](https://github.com/Dealer-s-Choice/dealers_choice/actions/workflows/msys2.yml)
[![msvc](https://github.com/Dealer-s-Choice/dealers_choice/actions/workflows/msvc.yml/badge.svg)](https://github.com/Dealer-s-Choice/dealers_choice/actions/workflows/msvc.yml)
[![CodeQL Advanced](https://github.com/Dealer-s-Choice/dealers_choice/actions/workflows/codeql.yml/badge.svg)](https://github.com/Dealer-s-Choice/dealers_choice/actions/workflows/codeql.yml)

# Dealer's Choice

Dealer's Choice is a cross-platform, networked multiplayer poker game
supporting draw, stud, and community-card variants, including Texas Hold'em
and Omaha, with optional wild cards. The deal rotates around the table, and
the dealer chooses the game before each hand.

> ⚠️ The server and networking code was primarily written by an LLM and has
> not been fully reviewed by a human network security expert. Any instructions
> regarding running the server should take that into account. This project
> attempts to use rigorous testing methods and anticipate security issues but,
> like any project, cannot guarantee the programs here are free of potential
> vulnerabilities.

## License

This project is licensed under the MIT License – see the
[LICENSE](https://github.com/Dealer-s-Choice/dealers_choice/blob/trunk/LICENSE)
file for details.

## Project Links

* [Source Code](https://github.com/Dealer-s-Choice/dealers_choice)
  * [Also on LibreGaming](https://git.libregaming.org/andy5995/dealers-choice)
* [Downloads](https://github.com/Dealer-s-Choice/dealers_choice/releases/latest)
* [Development Snapshots](https://github.com/Dealer-s-Choice/dealers-choice/releases/tag/snapshot)
* [Screenshots](https://dealer-s-choice.github.io/screenshots/)
* [Game Play](docs/GAME_PLAY.md)
* [Discussions](https://github.com/Dealer-s-Choice/dealers_choice/discussions)
* [Bug Reporting](https://github.com/Dealer-s-Choice/dealers_choice/issues)

## Games available

* [5-card single, double and triple draw](https://en.wikipedia.org/wiki/Draw_poker)
* 5-card showdown (Similar to 5-card draw, but with no discard/draw round)
* [5-card stud](https://en.wikipedia.org/wiki/Five-card_stud)
* [6-card stud](https://en.wikipedia.org/wiki/Stud_poker#Six-card_stud)
* [7-card stud](https://en.wikipedia.org/wiki/Seven-card_stud)
* [California lowball](https://en.wikipedia.org/wiki/Lowball_(poker))
* [Omaha](https://en.wikipedia.org/wiki/Omaha_hold_%27em)
* [Texas Hold'em](https://en.wikipedia.org/wiki/Texas_hold_%27em)
* [7-card no peek](https://youtu.be/0r6BI3NZsvo?si=wlBftL25LLQcL8C7)

Most of the games above can be played with the [Deuces (Twos) Wild
option](https://dealer-s-choice.github.io/docs/GAME_PLAY.html#using-wild-cards)
enabled.

The dealer normally chooses the game and whether deuces are wild. The person who
runs the server can set [both for everyone](docs/SERVER.md#allowed-games):

* `--game-type [n]` allows only one type of game. Each type has a number,
  which you can see with `--list-games`.
* `--deuces-wild [dealer|off|on]` lets the dealer choose (the default), or turns
  wild deuces off or on.

## Computer Opponents

The server can add bots to the table. See [docs/BOT.md](docs/BOT.md).

## Server

The server is a separate program (`dealers-choice-server`). It uses port
22777 by default. To run it:

    ./dealers-choice-server

There is not a native option to run the server as a daemon. If you wish to
daemonize the server, you can use the [docker-compose
file](https://github.com/Dealer-s-Choice/dealers_choice/tree/trunk/docker) or
[tmux](https://coderwall.com/p/purqma/use-tmux-for-a-poor-man-s-daemon).

### Network ports

The server uses two ports:

* **TCP 22777** (the game port, set with `--port`). Players connect to this.
  It must be reachable.
* **UDP 22787** (LAN discovery). Clients on the same network find servers
  automatically and list them under "Servers on LAN", using IPv4 limited
  broadcast and IPv6 link-local multicast (group `ff02::4443`) on this port. This
  is optional: without it, players can still join by typing the server's IP
  address in the connect screen.

If the server host runs a firewall, it must be configured to allow inbound
connections on these ports, or the server will not be found (and may not be
reachable at all). Restricting the rules to your local network is a good idea.
The client machine's firewall must also allow the server's discovery reply, so
a strict firewall there can block discovery too.

See [docs/SERVER.md](docs/SERVER.md) for server configuration options including
password protection.

## Client

To run the client, simply run the binary without any arguments. A game can not
be started until there is more than one player connected.

## Hardware Requirements

Dealer's Choice is a lightweight 2D application and runs on modest hardware.

| Component | Minimum |
|-----------|---------|
| OS        | Linux (kernel 4.x+), macOS 14, Windows 10 |
| CPU       | 1 GHz single-core |
| RAM       | 1 GB |
| Graphics  | Any display output supported by SDL2 |
| Storage   | 100 MB |
| Network   | LAN or internet connection to reach a server |
| Audio     | Optional — any audio output device |
| Display   | 1280 × 720 minimum, 1920 × 1080 recommended |

The server (`dealers-choice-server`) has no graphics, audio, or display
requirements. It does not use SDL2, so it can run on any system, including
headless servers.

## Player Config

See [docs/CONFIG.md](docs/CONFIG.md) for the settings, and
[docs/FILES.md](docs/FILES.md) for where the game keeps its files.

## Dedicated Servers

There are no supported public servers yet (see the
[road map](https://github.com/orgs/Dealer-s-Choice/projects/1)).

## Building

See [BUILD.md](https://github.com/Dealer-s-Choice/dealers_choice/blob/trunk/BUILD.md)

## Translating

See [docs/TRANSLATE.md](docs/TRANSLATE.md)

## Installing

### Linux

Download the AppImage from the [Releases
page](https://github.com/Dealer-s-Choice/dealers_choice/releases/latest), or install
it with [AppMan](https://github.com/ivan-hc/AM). The Releases page also has `.deb`
packages for Debian and Ubuntu.

The AppImage also contains the server. To run it:

```sh
./dealers_choice-*.AppImage dealers-choice-server
```

For 64-bit PCs there is also an archive
(`dealers-choice-*-linux-x86_64-filc.tar.xz`) with the client and the server,
built with [Fil-C](https://fil-c.org), a memory-safe C compiler. Dealer's Choice
offers this build as an experiment. Unpack it and run `./dealers-choice`. The
client draws without the graphics card, so it uses more of the processor than
the AppImage.

#### Flatpak

The Releases page also has a `.flatpak` file for 64-bit PCs (`x86_64`) and for
64-bit ARM (`aarch64`). To install it:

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

To build and install it yourself, you need `flatpak-builder`. Run this in a copy
of the repository:

```sh
flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
flatpak-builder --user --install --install-deps-from=flathub --force-clean _build_flatpak packaging/flatpak/io.github.dealer_s_choice.dealers-choice.yml
```

### Windows

Download the installer (`setup.exe`) from the [Releases
page](https://github.com/Dealer-s-Choice/dealers_choice/releases/latest).

### macOS

Install it with [Homebrew](https://brew.sh/):

```sh
brew tap dealer-s-choice/dealers_choice https://github.com/Dealer-s-Choice/dealers_choice
brew trust dealer-s-choice/dealers_choice
brew install dealers-choice
```

Homebrew does not load formulas from a third-party tap until you mark the tap
as trusted. That is what the `brew trust` line does.

## Libraries

These are some of the libraries used by Dealer's Choice. The source code is
bundled with this project and there is no need to install these dependencies.

* [miniaudio](https://miniaud.io/)
* [pcg-c-basic](https://www.pcg-random.org/using-pcg-c-basic.html)
* [canfigger](https://github.com/andy5995/canfigger/)
