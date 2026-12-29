# RTS behavior, saves and duels

The roster stores a behavior on each type. An armed mobile type has 24,192 combinations, including the original behavior at ID 0. These are combinations of five settings. Each setting changes a simulation rule, and its usefulness depends on the map and opponents. Buildings stay on the ground in Hold. Unarmed types can use support systems and, if mobile, a travel mode.

| Setting | Choices and effect |
|---|---|
| Weapon | Direct, Blast, Chain, Incendiary, Frost, EMP, Piercing, Leech, Demolition, Execution, Mortar, Flak |
| Support | Standard, Shield, Repair, Cloak, Detector, Regeneration, Haste, Salvage, Industry, Barrier, Cleanse, Armor |
| Priority | Nearest, Wounded, Threat, Buildings, Workers, Aircraft, Heavy |
| Stance | Hold, Hunt, Skirmish, Withdraw, Ambush, Retaliate |
| Movement | Ground, Air, Naval, Amphibious |

Use `Behavior{...}.id()` in C++ or change one axis with `with_behavior_choice(id,axis,choice)`. The persisted ID is the sum of the zero-based choice indices multiplied by 1, 12, 144, 1008 and 6048 in the table's order. `behavior_name` gives a compact name, and `behavior_description` explains each active option.

## Three combinations worth trying

- Give a fighter **Incendiary, Cloak, Workers, Ambush, Amphibious**. It can cross a river, wait until a target is within half range and prioritize harvesters. Fire burns for three seconds. Firing or taking damage exposes it for three seconds. A hostile unit within two cells or a powered detector within ten also reveals it. Explicit attacks override ambush.
- Put **Industry** within four cells of a factory and an ore field. Production and ore loading take half the usual time, rounded up. Add **Repair** nearby to heal the most damaged ally each second. A **Barrier** can add a quarter-hull shield alongside a unit's half-hull **Shield**. Piercing ignores both armor and shields.
- Give a ship **Flak, Detector, Aircraft, Skirmish, Naval**. Launch it from a factory bordering water. It prioritizes aircraft, does double damage to them, hits nearby aircraft and backs away during reload. Aircraft can cross buildings, cliffs and water on an independent occupancy layer. A mixed formation clicked near a shore seeks legal slots on both sides.

At 20 ticks per second, orders precede production, movement and a simultaneous volley. Ties use distance then stable entity ID. A chain can jump to two more visible enemies within three cells per hop. Blast can damage unseen enemies near the impact. Identical haste or industry auras do not stack. A wreck pays at most one salvage award. Gameplay checksums include the behavior IDs and effect timers when any type enables them. Classic rules retain the original checksum stream.

## Solo quicksaves

**F6** writes the current match to `%LOCALAPPDATA%\Switchyard\RTS\<initial-checksum>.syquick`. Each map and simulation ruleset has one slot. **F9** replays accepted orders in a separate world, checks the final simulation checksum, then pauses the restored game. Press **Esc** during reconstruction to keep the current match. Camera, selection and control groups reset on load. The versioned format supports 24 simulated hours and 100,000 accepted orders. Use the same game build.

## Head-to-head

Run the same map on both machines. The host plays the first faction and the guest plays the second. Choose the host's private IPv4 address for a trusted LAN or use `127.0.0.1` for two instances on the same PC. The default TCP port is 24868. There is no authentication, encryption, public matchmaking or reconnection. Both instances simulate the full world including fog-hidden units.

Once connected, play begins automatically. Destroy all enemy headquarters to win. The launch copy disables AI and solo objectives. The host checks ownership and legality, then commits up to eight requests per player per tick in player and request order. Each side can queue 32 requests. A preview can pass before a competing order spends the last credits or occupies a site. The guest replays accepted batches and compares every checksum. Divergence or disconnection stops play. Saves, pause, speed changes and local restarts are disabled during duels.

The headless `behavior_tests` exercise the catalog and solo restore. `duel_tests` cover two TCP peers, order ownership, matching checksums, mismatched maps, divergence and guest formations.
