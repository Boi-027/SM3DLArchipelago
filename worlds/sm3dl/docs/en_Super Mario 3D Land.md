# Super Mario 3D Land

Played in the 3D Land Recompiled PC port (European version), which connects to Archipelago itself.

**Checks:** course clears, golden flags, all Star Medals, checkpoint flags, secret exits, Toad Houses, Mystery Boxes.

**Items:** worlds, power-ups, the Star Medals that open gates, extra lives, time, reserve items, and traps.

Worlds open with their item, in any order. On the map, L and R jump between open worlds, Special Worlds included. Inside a world, courses are still beaten in order, and gates count the
Star Medals you *received*. A medal you pick up is only a check: it sends an item to somebody and adds nothing to
your own count. To get every Star Medal from other players, list it under `non_local_items` in your YAML. A locked power-up does nothing when touched.

A Toad House counts once you open its present.

Logic expects every power-up a course offers before asking for its medals or golden flag, so you can often go early.
