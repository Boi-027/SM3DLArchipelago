<div align="center">

# Super Mario 3D Land &times; Archipelago

**A multiworld randomizer for _Super Mario 3D Land_, running natively on the
[3D Land Recompiled](https://github.com/Okxmir/super-mario-3d-land-recompiled) PC port.**

<img src="docs/images/launcher.png" alt="The launcher: Play on the left, server, slot name and password on the right" width="720">

![Archipelago 0.6.4+](https://img.shields.io/badge/Archipelago-0.6.4%2B-6d8be8)
![3D Land Recompiled 1.1.11](https://img.shields.io/badge/3D%20Land%20Recompiled-1.1.11-e4372b)
![Game version EUR](https://img.shields.io/badge/SM3DL-European-3f8f5f)
![Checks](https://img.shields.io/badge/checks-up%20to%20550-f2b632)
![Status: early](https://img.shields.io/badge/status-early%20alpha-orange)
![License: MIT](https://img.shields.io/badge/license-MIT-lightgrey)

</div>

Every Star Medal, golden flag, checkpoint flag, secret exit and course clear is a check. Worlds, power-ups and the Star
Medals that open gates come from the multiworld. The Archipelago client is built into the game, and a launcher sets
everything up for you.

---

## Contents
- [Features](#features)
- [What you need](#what-you-need)
- [Install with the launcher](#install-with-the-launcher)
- [Play](#play)
- [Options](#options)
- [Building from source](#building-from-source)
- [Notes](#notes)

---

## Features

### Built-in client and chat
The game's window has an **Archipelago** menu, right after FPS: connect, chat, messages and tracker. Your checks, what
you get and what your friends find fade in at the bottom left in colour. Press **T** to talk to everyone or type
`!hint`.

<img src="docs/images/chat.jpg" alt="The chat open over the map, with the tracker in the corner" width="480">

### Tracker
**F2** shows your worlds, power-ups and Star Medals. On the map it counts the checks left in each open world; in a
course it lists that course's checks and ticks them off as you go.

<img src="docs/images/tracker.jpg" alt="Course 1-1 with its six checks listed" width="480">

### Worlds in any order
Each world opens with its own item, so World 4 can come before World 2. **L** and **R** on the map jump between the
worlds you have, Special Worlds included.

<img src="docs/images/worlds.jpg" alt="Worlds 1, 4, 5 and 8 open, the rest locked, and the Archipelago menu" width="480">

### Star Medals from the multiworld
Gates count the Star Medals you've **received**. One you pick up is a check: it sends an item to somebody and adds
nothing to your own count.

The medals wear Archipelago's logo, in the courses and on the counters, and so does the title's O: if you see it on the
title and file select, the randomizer is installed.

<img src="docs/images/title.jpg" alt="File select, with Archipelago's logo as the O of MARIO" width="340"> <img src="docs/images/medal.jpg" alt="A Star Medal with Archipelago's logo" width="480">

### Power-ups to find
Super Mushroom, Fire Flower, Super Leaf, Statue Leaf, Boomerang Flower and Super Star do nothing until you receive them.

### Filler, traps and DeathLink
Extra lives, time, and items for the reserve slot. Traps halve the clock, take your power-up, reverse the controls or
stop you dashing. With **DeathLink**, lose a life and everyone on it does too, and the other way round.

### Its own saves
Every run gets its own save. Your normal save is never touched, and checks made offline are sent when you reconnect.

---

## What you need

| | |
|---|---|
| **Game** | Your own dump of *Super Mario 3D Land*, **European** version (`CTR-P-AREP`), decrypted, as `.3ds`, `.cci` or `.cxi` |
| **PC** | Windows 10 or 11, 64-bit, with about 5 GB free |
| **Archipelago** | **0.6.4** or later, to generate seeds and host |

> [!IMPORTANT]
> This repository and the launcher contain **no Nintendo files** and no game code. The game is built on your PC, from
> your own dump.

---

## Install with the launcher

1. Download **SM3DL.AP.Launcher.exe** from [Releases](https://github.com/Boi-027/SM3DLArchipelago/releases/latest) and
   open it. It isn't signed, so Windows may ask: **More info**, then **Run anyway**.
2. Press **Set up the game** and choose your ROM.
3. Pick the game's language, its folder and, if you like, the HD textures.
4. Press **Build**. It takes 3 to 20 minutes the first time, depending on your PC and connection.

<img src="docs/images/launcher-build.png" alt="The launcher building the game" width="600">

The launcher downloads 3D Land Recompiled's source and the tools it needs, adds the Archipelago client, builds the game,
puts the logo on your copy's medals, and puts `sm3dl.apworld` into Archipelago. Everything stays in the game's folder: delete that folder to uninstall.

---

## Play

1. Press **Options file (YAML)** in the launcher, edit `Super Mario 3D Land.yaml`, and generate and host a seed with it.
2. Enter the server (`archipelago.gg:38281`), slot name and password, and press **Play**. The game connects on its own,
   restarting once for a new run.
3. Start a new file and play.

| Key | What it does |
|---|---|
| T | Chat (Enter sends, Esc closes) |
| F2 | Tracker |
| L / R on the map | Previous / next open world |

A world you receive while on the map shows up the next time the map loads.

---

## Options

| Option | Default | What it does |
|---|:---:|---|
| `goal` | bowser | `bowser`: beat Bowser in 8-Castle 2 (100 Star Medals); `special_bowser`: clear S8-Castle (290); `medal_hunt`: receive enough Star Medals |
| `special_worlds` | off | Adds the eight Special Worlds (287 checks become 550) |
| `medal_hunt_goal` | 75 | Star Medals needed for `medal_hunt` |
| `extra_medals` | 20 | Percent of spare Star Medals in the pool |
| `shuffle_power_ups` | on | Power-ups are items to find |
| `gold_flag_checks` | on | The top of each goal pole |
| `checkpoint_checks` | on | Each checkpoint flag |
| `secret_exit_checks` | on | The warp pipes hidden in 1-2 and 4-2 |
| `toad_house_checks` | on | Toad Houses (open the present) and Mystery Boxes |
| `trap_percentage` | 15 | Percent of filler that becomes traps |
| `death_link` | off | DeathLink |

> [!TIP]
> The included YAML has `non_local_items: ["Star Medal"]`, which puts all your Star Medals in other players' games.
> Remove that line to play alone.

---

## Building from source

With Python 3.12 and `pip install pillow pyinstaller`:

```sh
python launcher/launcher.py          # the launcher, from source
python launcher/launcher.py --setup  # the same setup without its window
python launcher/build_launcher.py    # dist/SM3DL.AP.Launcher.exe
```

| Folder | What's in it |
|---|---|
| `client` | The client inside the game: server connection, game hooks, chat and tracker |
| `patch` | Adds the client to 3D Land Recompiled's source and builds it |
| `launcher` | The launcher |
| `worlds/sm3dl` | The Archipelago world; `tools/package_world.py` packs it |
| `tools` | `make_data.py` makes the world's course list from your own game files |

---

## Notes

- **Early alpha.** Tested in the game: medals, golden and checkpoint flags, clears, the 1-2 secret exit, Toad Houses,
  medal gates, world locks, the Fire Flower's lock, DeathLink both ways and reconnecting. A full run to Bowser hasn't
  been played yet: [tell me](https://github.com/Boi-027/SM3DLArchipelago/issues) what breaks.
- The American and Japanese versions aren't supported, because 3D Land Recompiled isn't made for them.
- Logic expects every power-up a course offers before it asks for that course's medals or golden flag.

## Credits

[3D Land Recompiled](https://github.com/Okxmir/super-mario-3d-land-recompiled) by Okxmir and contributors, whose
launcher this one takes its look from; [Archipelago](https://archipelago.gg); HD textures by
[Henriko Magnifico](https://www.henrikomagnifico.com/super-mario-3d-land-hd). Super Mario 3D Land belongs to Nintendo;
this is an unofficial fan project.
