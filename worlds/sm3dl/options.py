from dataclasses import dataclass

from Options import Choice, DeathLink, DefaultOnToggle, PerGameCommonOptions, Range, StartInventoryPool, Toggle


class Goal(Choice):
    """What finishes your game.
    bowser: beat Bowser in 8-Castle 2 (needs 100 Star Medals).
    special_bowser: clear S8-Castle, the end of the Special Worlds (needs 290 Star Medals).
    medal_hunt: receive a number of Star Medals (see Medal Hunt Goal)."""
    display_name = "Goal"
    option_bowser = 0
    option_special_bowser = 1
    option_medal_hunt = 2
    default = 0


class SpecialWorlds(Toggle):
    """Add the eight Special Worlds. The special_bowser goal always adds them."""
    display_name = "Special Worlds"


class MedalHuntGoal(Range):
    """Star Medals to receive for the medal_hunt goal. Lowered if the item pool has no room for that many."""
    display_name = "Medal Hunt Goal"
    range_start = 10
    range_end = 250
    default = 75


class ExtraMedals(Range):
    """Percent of extra Star Medals in the pool, on top of what the highest gate (or the hunt) needs."""
    display_name = "Extra Star Medals"
    range_start = 0
    range_end = 50
    default = 20


class ShufflePowerUps(DefaultOnToggle):
    """Power-ups do nothing until you receive them. Off: you start with all of them."""
    display_name = "Unlockable Power-Ups"


class GoldFlagChecks(DefaultOnToggle):
    """Reaching the top of the goal pole (the golden flag) is a check."""
    display_name = "Golden Flag Checks"


class CheckpointChecks(DefaultOnToggle):
    """Touching a checkpoint flag is a check."""
    display_name = "Checkpoint Flag Checks"


class SecretExitChecks(DefaultOnToggle):
    """Entering the warp pipes hidden in two courses is a check."""
    display_name = "Secret Exit Checks"


class ToadHouseChecks(DefaultOnToggle):
    """Opening the present in a Toad House is a check, and so is finishing a Mystery Box."""
    display_name = "Toad House and Mystery Box Checks"


class TrapPercentage(Range):
    """Percent of filler items replaced by traps."""
    display_name = "Trap Percentage"
    range_start = 0
    range_end = 100
    default = 15


@dataclass
class SM3DLOptions(PerGameCommonOptions):
    start_inventory_from_pool: StartInventoryPool
    goal: Goal
    special_worlds: SpecialWorlds
    medal_hunt_goal: MedalHuntGoal
    extra_medals: ExtraMedals
    shuffle_power_ups: ShufflePowerUps
    gold_flag_checks: GoldFlagChecks
    checkpoint_checks: CheckpointChecks
    secret_exit_checks: SecretExitChecks
    toad_house_checks: ToadHouseChecks
    trap_percentage: TrapPercentage
    death_link: DeathLink
