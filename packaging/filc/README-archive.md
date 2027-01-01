# Dealer's Choice, built with Fil-C

This build is for Linux on 64-bit PCs (x86_64). It has the client, the server
and everything they need. [Fil-C](https://fil-c.org) is a memory-safe C
compiler: if the program is about to use memory in a wrong way, it stops.
Dealer's Choice offers this build as an experiment.

To play:

```sh
./dealers-choice
```

To run a server:

```sh
./dealers-choice-server
```

Keep the `data` folder next to the programs.

- The client draws without the graphics card, so it uses more of the processor
  than the AppImage.
- It needs an X11 desktop, or Xwayland on a Wayland desktop.
- Sound needs PulseAudio, or PipeWire with its PulseAudio service. Without one
  of them, the game is silent.

If a program stops with "filc safety error", Fil-C has probably found a bug in
the game. Please [report
it](https://github.com/Dealer-s-Choice/dealers-choice/issues) with the text
that it printed.

## Licenses

Dealer's Choice is under the MIT License (see `LICENSE`). The programs also
contain other libraries. Their licenses are in the `licenses` folder.

Two of these libraries, for sound, are under the GNU Lesser General Public
License (LGPL), version 2.1 or later: PulseAudio's client library (libpulse) and
libsndfile. You may change them and build the programs again. The
`sources` folder has what you need:

- the source code of both libraries
- the scripts and patches used for this build

The source code of Dealer's Choice is on GitHub:

