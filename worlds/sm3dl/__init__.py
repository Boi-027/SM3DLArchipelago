"""Super Mario 3D Land Recompiled. The game connects by itself: Archipelago menu > Connect."""
from BaseClasses import Item, ItemClassification as IC, Location, Region, Tutorial
from Options import OptionError
from worlds.AutoWorld import WebWorld, World

from .data import COURSES
from .options import SM3DLOptions

GAME = "Super Mario 3D Land"

# Shared with client/archipelago.cpp. Locations: BASE + course index * STRIDE + kind.
BASE = 3_900_000
STRIDE = 16
CLEAR, GOLD_FLAG, MEDAL, CHECKPOINT, SECRET_EXIT = 0, 1, 2, 5, 6

WORLDS = {w: f"World {w + 1}" if w < 8 else f"Special World {w - 8}" for w in (*range(8), *range(9, 17))}
POWER_UPS = ["Super Mushroom", "Fire Flower", "Super Leaf", "Statue Leaf", "Boomerang Flower", "Super Star"]
FILLER = ["1-Up Mushroom", "3-Up Moon", "+100 Time", "Reserve Super Mushroom", "Reserve Fire Flower",
          "Reserve Super Leaf", "Reserve Boomerang Flower"]
TRAPS = ["Timer Trap", "Power-Down Trap", "Reverse Controls Trap", "No Dash Trap"]

ITEMS: dict[str, tuple[int, IC]] = {
    WORLDS[w]: (BASE + 100 + (w + 1 if w < 8 else w), IC.progression) for w in WORLDS if w}
ITEMS |= {name: (BASE + 200 + i, IC.useful if name == "Super Mushroom" else IC.progression)
          for i, name in enumerate(POWER_UPS)}
ITEMS["Star Medal"] = (BASE + 300, IC.progression_deprioritized_skip_balancing)
ITEMS |= {name: (BASE + 400 + i, IC.filler) for i, name in enumerate(FILLER)}
ITEMS |= {name: (BASE + 500 + i, IC.trap) for i, name in enumerate(TRAPS)}


def course_checks(course) -> dict[str, int]:
    index, _, name, _, kind, pole, checkpoint, secret, _ = course
    base = BASE + index * STRIDE
    if kind == "visit":
        return {name: base + CLEAR}
    checks = {f"{name} - Clear": base + CLEAR}
    if pole:
        checks[f"{name} - Golden Flag"] = base + GOLD_FLAG
    for n in range(3):
        checks[f"{name} - Star Medal {n + 1}"] = base + MEDAL + n
    if checkpoint:
        checks[f"{name} - Checkpoint Flag"] = base + CHECKPOINT
    if secret:
        checks[f"{name} - Secret Exit"] = base + SECRET_EXIT
    return checks


GOAL_COURSE = {0: 71, 1: 135}  # course indexes: the last castles of World 8 and Special World 8


class SM3DLItem(Item):
    game = GAME


class SM3DLLocation(Location):
    game = GAME


class SM3DLWeb(WebWorld):
    tutorials = [Tutorial("Setup", "Playing Super Mario 3D Land Recompiled with Archipelago.", "English",
                          "setup_en.md", "setup/en", ["Boi-027"])]


class SM3DLWorld(World):
    """Mario's first 3D adventure on a handheld. Star Medals, golden flags, checkpoint flags, clears, secret exits,
    Toad Houses and Mystery Boxes are checks; worlds, power-ups and the Star Medals that open gates are items."""
    game = GAME
    web = SM3DLWeb()
    options_dataclass = SM3DLOptions
    options: SM3DLOptions
    item_name_to_id = {name: data[0] for name, data in ITEMS.items()}
    location_name_to_id = {name: i for course in COURSES for name, i in course_checks(course).items()}
    item_name_groups = {"Worlds": {name for w, name in WORLDS.items() if w}, "Power-Ups": set(POWER_UPS), "Traps": set(TRAPS)}
    medal_goal = 0

    def generate_early(self) -> None:
        if self.options.goal == self.options.goal.option_special_bowser:
            self.options.special_worlds.value = 1
        if not self.options.shuffle_power_ups:
            for name in POWER_UPS:
                self.multiworld.push_precollected(self.create_item(name))

    def create_item(self, name: str) -> SM3DLItem:
        return SM3DLItem(name, ITEMS[name][1], ITEMS[name][0], self.player)

    def get_filler_item_name(self) -> str:
        return self.random.choice(FILLER)

    def courses(self):
        return [c for c in COURSES if c[1] < 8 or self.options.special_worlds]

    def wanted(self, course) -> dict[str, int]:
        options = self.options
        if course[4] == "visit" and not options.toad_house_checks:
            return {}
        off = {kind for kind, on in ((GOLD_FLAG, options.gold_flag_checks), (CHECKPOINT, options.checkpoint_checks),
                                     (SECRET_EXIT, options.secret_exit_checks)) if not on}
        return {name: i for name, i in course_checks(course).items() if (i - BASE) % STRIDE not in off}

    def create_regions(self) -> None:
        player = self.player
        menu = Region("Menu", player, self.multiworld)
        self.multiworld.regions.append(menu)
        goal_course = GOAL_COURSE.get(self.options.goal.value)
        self.top_gate = 0
        previous, world = menu, None
        for course in self.courses():
            index, w, name, gate, kind, *_, powers = course
            region = Region(name, player, self.multiworld)
            self.multiworld.regions.append(region)
            # A world's courses are beaten in order, so a gate also holds back the courses after it.
            if w != world:
                previous, world = menu, w
                rule = (lambda state, item=WORLDS[w]: state.has(item, player)) if w else None
            else:
                rule = None
            if gate:
                world_rule = rule
                rule = (lambda state, n=gate, r=world_rule: state.has("Star Medal", player, n) and (not r or r(state)))
                self.top_gate = max(self.top_gate, gate)
            previous.connect(region, name, rule)
            previous = region
            for check, address in self.wanted(course).items():
                offset = (address - BASE) % STRIDE
                if index == goal_course and offset == CLEAR:
                    location = SM3DLLocation(player, check, None, region)
                    location.place_locked_item(SM3DLItem("Victory", IC.progression, None, player))
                else:
                    location = SM3DLLocation(player, check, address, region)
                    if powers and kind == "course" and (offset in (GOLD_FLAG, SECRET_EXIT) or MEDAL <= offset < MEDAL + 3):
                        # Cautious: expect every power-up the course itself offers.
                        location.access_rule = lambda state, p=powers: state.has_all(p, player)
                region.locations.append(location)

    def create_items(self) -> None:
        options = self.options
        pool = [self.create_item(WORLDS[w]) for w in WORLDS if w and (w < 8 or options.special_worlds)]
        if options.shuffle_power_ups:
            pool += [self.create_item(name) for name in POWER_UPS]
        slots = len(self.multiworld.get_unfilled_locations(self.player)) - len(pool)
        need = self.top_gate
        if options.goal == options.goal.option_medal_hunt:
            self.medal_goal = min(options.medal_hunt_goal.value, slots * 3 // 4)
            need = max(need, self.medal_goal)
        if need > slots:
            raise OptionError(f"{self.player_name}: {GAME} needs {need} Star Medals but only {slots} checks are left for "
                              "them. Turn on more kinds of checks.")
        medals = max(need, min(slots * 4 // 5, need + need * options.extra_medals.value // 100))
        pool += [self.create_item("Star Medal") for _ in range(medals)]
        for _ in range(slots - medals):
            trap = self.random.randint(1, 100) <= options.trap_percentage.value
            pool.append(self.create_item(self.random.choice(TRAPS) if trap else self.get_filler_item_name()))
        self.multiworld.itempool += pool
        # Medals fill most of the pool, so open up enough places for them at the start.
        early = self.multiworld.early_items[self.player]
        for name in self.random.sample([WORLDS[w] for w in range(1, 8)], 2):
            early[name] = 1
        if options.shuffle_power_ups:
            early["Super Leaf"] = 1

    def set_rules(self) -> None:
        if self.options.goal == self.options.goal.option_medal_hunt:
            self.multiworld.completion_condition[self.player] = \
                lambda state: state.has("Star Medal", self.player, self.medal_goal)
        else:
            self.multiworld.completion_condition[self.player] = lambda state: state.has("Victory", self.player)

    def fill_slot_data(self) -> dict:
        return {"goal": self.options.goal.value, "medal_goal": self.medal_goal,
                "special_worlds": self.options.special_worlds.value, "death_link": self.options.death_link.value}
