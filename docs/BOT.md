# Bots

A bot is a computer player that follows simple rules. The server runs the bots.
There is no separate program to install, and a bot does not need a password.

## Add a bot during a game

An admin sees an **Add bot** button next to the Kick and Ban buttons. The button
is there in the lobby and during a game, while there is an empty seat at the
table. A player who joins with the [server password](SERVER.md#password) is an
admin.

To remove a bot, select it in the player list and use **Kick**. Ban does the
same thing for a bot.

## Start the server with bots

Use the `--bots` option:

```sh
./dealers-choice-server --bots 2
```

Or set the number in [`server.conf`](SERVER.md#settings-file):

```
bots = 2
```

The server adds bots only when it starts. After that, only an admin can add one.

## When the table is full

- A bot gives up its seat when a person wants to join. During a hand, the bot
  folds and the new player watches until the next hand. The bot does not come
  back by itself.
- The server keeps the seat of a player who loses the connection. When an admin
  adds a bot and no other seat is empty, the bot takes that seat. The player can
  still join again, but starts with new coins.
