# Config

## Files

### Your files

The game creates these files when it needs them.

| System | Settings | Session files |
|---|---|---|
| Linux | `~/.config/dealers-choice/player.conf` | `$XDG_RUNTIME_DIR/dealers-choice/`, usually `/run/user/1000/dealers-choice/` |
| macOS, BSD | `~/.config/dealers-choice/player.conf` | `~/.cache/dealers-choice/` |
| Windows | `%APPDATA%\dealers-choice\player.conf` | `%LOCALAPPDATA%\dealers-choice\Cache\` |

- A session file lets you take back your seat and coins if you lose the
  connection. The game deletes session files that are more than 30 days old. You
  can delete them at any time while you are not playing.
- On Linux, macOS and BSD, the game uses `XDG_RUNTIME_DIR` if it is set, you own
  that folder, and its mode is 0700. If not, it uses `~/.cache/dealers-choice/`.
- On the same systems, `XDG_CONFIG_HOME` and `XDG_CACHE_HOME` replace
  `~/.config` and `~/.cache`.

### Game data

The images, fonts, sounds and the default `server.conf` are in one folder. The
game looks for it in this order:

1. The folder named in the `DEALERSCHOICE_DATADIR` environment variable
2. `data`, next to the program (Windows)
3. `../share/dealers-choice`, from the folder of the program. For a program in
   `/usr/bin`, this is `/usr/share/dealers-choice`.
4. The folder that was set when the game was built

An update can replace the `server.conf` in this folder. To keep your changes,
copy the file to another place and start the server with `--conf`.

### Files you ask for

The game writes these only if you use the option:

| Option | Program | Contents |
|---|---|---|
| `--log-file [path]` | game and server | Messages for finding problems |
| `--log-game-results [path]` | server | The result of each hand |
| `--log-hands [path]` | server | The cards of each hand, for testing |
| `--json [path]` | [registry](REGISTRY.md) | The current list of servers |

## Server Config

The server reads
[data/server.conf](https://github.com/Dealer-s-Choice/dealers_choice/blob/trunk/data/server.conf)
on startup (or the file specified via `--conf`). See [Files](#files) for its location.

### Password

Password authentication requires libsodium. If the build was compiled without
it, any configured password is ignored and a warning is printed at startup.

The password makes a player an [admin](#admin-controls). Players do not need it
to join:

```
password = mysecretpassword
```

If the value is empty, nobody can be an admin.

The `DC_PASSWORD` environment variable takes precedence over `server.conf`:

```
DC_PASSWORD=mysecretpassword ./dealers-choice-server
```

A player can set the password in the same two ways.

### Admin controls

Any client that authenticates with the server password is granted admin status
for that session. An admin can use these buttons in the lobby and
during a game:

- **Add bot** — a computer player joins the table. See [Bots](BOT.md).
- **Kick** — the target player is immediately disconnected and their coins are
  reset to the starting amount.
- **Ban** — same as kick, but the player's IP address is added to an in-memory
  ban list so they cannot reconnect for the duration of the server session.
  Bans are not persisted to disk and are cleared when the server restarts.

An admin cannot kick or ban themselves.

### Bots

The number of [bots](BOT.md) at the table when the server starts:

```
bots = 2
```

The `--bots` option overrides this value.

### Allowed games

By default, the dealer chooses the game and whether deuces are wild. Two
command-line options change this. They have no `server.conf` setting.

`--game-only` allows only one game. It takes the number of the game, which
`--list-games` prints. For example, 7-card no peek is number 10:

```sh
./dealers-choice-server --list-games
./dealers-choice-server --game-only 10
```

`--deuces-wild` sets the rule for wild deuces:

- `dealer`: the dealer chooses (default)
- `off`: deuces are never wild
- `on`: deuces are wild in every game that supports them

### Bet amounts

The bet amounts shown during a game (as a notched bet-amount scale) are
configured as a comma-separated list:

```
bet_amounts = list, 100, 250, 500
```

Up to 8 values are supported. The hotkeys `1`–`8` map to each amount in
order. The first value is also used to scale the coin display in the pot.

---

## Player Config

When you run the client from a terminal, you'll see the path to your config
file. You can edit settings from the Settings menu on the startup screen, or
by editing the file directly.

## Sound

```
sound.volume = 7 # You can use a range of 0 - 10
sound.notify.turn = yes # Use "no" to disable your turn audio notification
```

## Connection

```
connect.attempts = 6 # Number of connection attempts before giving up
```

## Server browser

The connect screen can list internet servers. It gets the list from a registry
(see the [registry guide](REGISTRY.md)). By default none is set, and the list
stays empty. Set one in the game's Settings, or in your
[`player.conf`](#files):

```
registry = registry.example.org
```

To stop the client contacting the registry for one run, start it with:

```
dealers-choice --disable-registry-browser
```

This only affects the internet server list. LAN discovery is separate and is
not changed by it.

## LAN discovery port

The client and the servers on your LAN must agree on one UDP port, which
defaults to 22787. Change it only if that port is already taken, and change it
on every machine:

```
dealers-choice --discovery-port 22800
dealers-choice-server --discovery-port 22800
```

To keep the change, set `lan_discovery_port` in `player.conf` (or the game's
Settings) and in `server.conf`. The flag wins over the file.

## Language

To use a language that is different from your system's default:

```
language = de
```

The value must match the name of a `.po` translation file, without the `.po`
ending.

You can see the available languages in the [po
directory](https://github.com/Dealer-s-Choice/dealers_choice/tree/trunk/po).

## Game-play hotkeys

In-game keys are set in your [`player.conf`](#files); see **[keys.md](keys.md)** for the
full list and how to change them.
