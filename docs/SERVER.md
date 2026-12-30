# Server

To start the server, and for the network ports it uses, see the
[README](https://github.com/Dealer-s-Choice/dealers_choice#server). To run it
with Docker or systemd, see
[Running a server](https://github.com/Dealer-s-Choice/dealers_choice/blob/trunk/docker/README.md).
`dealers-choice-server --help` lists all the options.

## Settings file

The server reads its settings from
[`server.conf`](https://github.com/Dealer-s-Choice/dealers_choice/blob/trunk/data/server.conf)
when it starts. To use your own copy, give its path with `--conf`. The default
file is with the [game data](FILES.md#game-data).

## Password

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

## Admin controls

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

## Bots

The number of [bots](BOT.md) at the table when the server starts:

```
bots = 2
```

The `--bots` option overrides this value.

## Allowed games

By default, the dealer chooses the game and whether deuces are wild. Two
command-line options change this. They have no `server.conf` setting.

`--game-only` allows only one game. Every game has a number, and `--list-games`
prints the games with their numbers. For example, 7-card no peek is number 10:

```sh
./dealers-choice-server --list-games
./dealers-choice-server --game-only 10
```

`--deuces-wild` sets the rule for wild deuces:

- `dealer`: the dealer chooses (default)
- `off`: deuces are never wild
- `on`: deuces are wild in every game that supports them

## Bet amounts

The bet amounts shown during a game (as a notched bet-amount scale) are
configured as a comma-separated list:

```
bet_amounts = list, 100, 250, 500
```

Up to 8 values are supported. The hotkeys `1`–`8` map to each amount in
order. The first value is also used to scale the coin display in the pot.

## Logs

The server prints its messages in the terminal. `--verbose` prints more,
including the reasons for what bots do. To write messages or game results to a
file, see [Files you ask for](FILES.md#files-you-ask-for).
