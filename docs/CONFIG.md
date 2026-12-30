# Player settings

You can change these settings on the Settings screen, or edit
[`player.conf`](FILES.md#your-files) yourself. For the settings of a server, see
[SERVER.md](SERVER.md).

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
[`player.conf`](FILES.md#your-files):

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
The Windows version is in English only.

## Game-play hotkeys

In-game keys are set in your [`player.conf`](FILES.md#your-files); see **[keys.md](keys.md)** for the
full list and how to change them.
