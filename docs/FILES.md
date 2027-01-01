# Files

Where the game and the server look for files, and where they write them.

## Your files

The game creates these files when it needs them.

Your settings are in `player.conf`:

| System | Folder of `player.conf` |
|---|---|
| Linux, macOS, BSD | `~/.config/dealers-choice/` |
| Windows | `%APPDATA%\dealers-choice\` |

A session file lets you take back your seat and coins if you lose the
connection. The game deletes session files that are more than 30 days old. You
can delete them at any time while you are not playing.

| System | Folder of the session files |
|---|---|
| Linux | `$XDG_RUNTIME_DIR/dealers-choice/`, usually `/run/user/1000/dealers-choice/` |
| macOS, BSD | `~/.cache/dealers-choice/` |
| Windows | `%LOCALAPPDATA%\dealers-choice\Cache\` |

- On Linux, macOS and BSD, the game uses `XDG_RUNTIME_DIR` if it is set, you own
  that folder, and its mode is 0700. If not, it uses `~/.cache/dealers-choice/`.
- On the same systems, `XDG_CONFIG_HOME` and `XDG_CACHE_HOME` replace
  `~/.config` and `~/.cache`.

The Flatpak version keeps its files apart from other versions of the game:

| File | Folder in the Flatpak version |
|---|---|
| `player.conf` | `~/.var/app/io.github.dealer_s_choice.dealers-choice/config/dealers-choice/` |
| Session files | `$XDG_RUNTIME_DIR/.flatpak/io.github.dealer_s_choice.dealers-choice/xdg-run/dealers-choice/` |

## Game data

The images, fonts, sounds and the default `server.conf` are in one folder. On
Windows, the translations are there too. The game looks for the folder in this
order:

1. The folder named in the `DEALERSCHOICE_DATADIR` environment variable
2. `data`, next to the program
3. `../share/dealers-choice`, from the folder of the program. For a program in
   `/usr/bin`, this is `/usr/share/dealers-choice`.
4. The folder that was set when the game was built

On OpenBSD, only 1 and 4 work.

An update can replace the `server.conf` in this folder. To keep your changes,
copy the file to another place and start the server with `--conf`.

## Files you ask for

The game writes these only if you use the option:

| Option | Program | Contents |
|---|---|---|
| `--log-file [path]` | game and server | Messages for finding problems |
| `--log-game-results [path]` | server | The result of each hand |
| `--log-hands [path]` | server | The cards of each hand, for testing |
| `--json [path]` | [registry](REGISTRY.md) | The current list of servers |

The Docker image and the systemd service use some of these options. See
[Running a server](https://github.com/Dealer-s-Choice/dealers_choice/blob/trunk/docker/README.md)
for where they put the files.
