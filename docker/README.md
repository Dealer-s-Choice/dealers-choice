# Running a Dealer's Choice server

> **Warning: server hosting is experimental.**
> The dedicated server has had only limited testing. Things may break, and the
> network protocol is not final. For now, only run a public or shared server if
> you are adventurous and do not mind problems. The game client is the main,
> well-tested program; the server is new.

There are two ways to run the server: with Docker Compose, or directly as a
systemd service.

## Docker Compose

You need Docker and the Compose plugin.

The server is opt-in. A plain `docker compose up` starts nothing.

1. Copy the example settings file and edit it:

       cp env.example .env

   Set `DC_PASSWORD` if you want to be an admin on your server. Players do not
   need the password to join.

2. Start the server in this directory:

       docker compose --profile server up -d

3. Stop everything:

       docker compose down

### Settings (`.env`)

All settings are optional. See `env.example`.

| Variable | Meaning | Default |
|---|---|---|
| `DC_PASSWORD` | A player who joins with this password is an admin. | (none) |
| `DC_PORT` | Host port the server is published on. | `22777` |
| `DC_IMAGE` | Container image to run. | `ghcr.io/dealer-s-choice/dealers_choice:latest` |
| `DC_CONFIG_DIR` | Host folder mounted at `/dc_config` (put `server.conf` here). | (none) |
| `DC_OUTPUT_DIR` | Host folder mounted at `/dc_output` where the server writes its logs. | (none) |
| `DC_EXTRA_ARGS` | Extra command-line options for the server. | (none) |

The server writes a hand log and a results log automatically. They are named by
`DC_PORT` and placed under the `/dc_output` mount:

    hands-22777.txt
    results-22777.md

Naming the files by port lets you run two servers (with different `DC_PORT`
values) without their logs colliding. Set `DC_OUTPUT_DIR` to choose where they
land on the host.

The server does not read `DC_CONFIG_DIR` or `DC_OUTPUT_DIR` itself. They only
set where the host folders are mounted. Use `DC_EXTRA_ARGS` for anything else,
such as a config file or a server name:

    DC_EXTRA_ARGS=--conf /dc_config/server.conf --name "My Table"

`DC_IMAGE` defaults to the `:latest` tag, which follows the development version
(the current git trunk), not a stable release. To pin a released version, set a
version tag (replace `vX.Y.Z` with a real version from the releases page):

    DC_IMAGE=ghcr.io/dealer-s-choice/dealers_choice:vX.Y.Z

### Bots (optional)

To start the server with [bots](../docs/BOT.md) at the table, add `--bots` to
the server options:

    DC_EXTRA_ARGS=--bots 2

## systemd (without Docker)

If you installed Dealer's Choice on a Linux system, you can run the server as a
systemd service. An example unit file is in
[`packaging/systemd/dealers-choice-server.service`](../packaging/systemd/dealers-choice-server.service).

1. Copy the unit file:

       sudo cp packaging/systemd/dealers-choice-server.service /etc/systemd/system/

2. Create the settings folder, then create the file
   `/etc/dealers-choice/server.env` with this content:

       DC_PASSWORD=your-password-here
       DC_EXTRA_ARGS=--conf /etc/dealers-choice/server.conf --log-game-results /var/lib/dealers-choice/game_results.md

   `DC_EXTRA_ARGS` is optional. If you do not need a `server.conf`, leave that
   line out and just set `DC_PASSWORD`. Keep the file private:

       sudo install -d /etc/dealers-choice
       sudo chmod 600 /etc/dealers-choice/server.env

3. (Optional) Put a `server.conf` at `/etc/dealers-choice/server.conf` if you
   referenced it in `DC_EXTRA_ARGS` above.

4. Enable and start it:

       sudo systemctl daemon-reload
       sudo systemctl enable --now dealers-choice-server

The service writes game results under `/var/lib/dealers-choice/`. Read its log
with `journalctl -u dealers-choice-server`.
