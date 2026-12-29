# Iron Basin strategy lab

Race a rival crew to secure **Crown Ridge**. You need control of the ridge, at least **100 magnetite** and no rival assets in that sector for 20 consecutive ticks. At normal speed that's one second. The concession expires after two minutes.

Iron Basin is a single-player prototype for testing production, trade-offs and territorial control. It uses a sector view, scripted opponents and a separate `.systrategy` format. For isometric movement, combat, fog of war and network duels, use the [RTS editor](Skirmish.md).

[Play](#play-as-kiln-collective) · [Edit and export](#change-the-victory-target) · [File format](#project-format) · [C++ integration](#integrate-the-simulation)

## Play as Kiln Collective

Choose **Canvas → Project → Iron Basin strategy lab** in Studio after stopping any playtest. An exported strategy game opens directly in the sector view.

1. Choose **Play as Kiln Collective** before issuing an order. To watch the reference run instead, choose **Watch all scripted orders** and click **Run**.
2. Select the foundry, choose **Ore carrier** and click **Produce**, then **Run**. Buying the carrier leaves 40 magnetite.
3. When the new carrier is selected, click **Collect**. Two deliveries bring your stock to 60. You can now afford an extractor.
4. Choose **Crown Ridge** and click **Dispatch**. After arrival click **Capture sector**. The carrier needs 40 uncontested ticks to take control.
5. With the ridge secured, select the carrier and produce a **Bucket extractor**. It costs 60 and takes 60 ticks to build.
6. Select the new extractor and click **Collect**. Each delivery adds 25 magnetite every 20 ticks. Watch the objective timer once your fourth delivery arrives.

Use **Pause** to queue orders and **Step** to advance one tick. Run at 1×, 2× or 4×. **Restart** resets the world and unlocks role selection.

### When an order stalls

| Symptom | What to check |
|---|---|
| A capture resets | A rival capture-capable unit is present. Only one team's capture-capable units can occupy a sector during a claim. |
| Production or stationary collection stops | Check ownership. Both require allied territory. A mobile carrier can gather from a compatible deposit in any sector it reaches. |
| A carrier cannot leave | Its production queue must be empty. **Cancel last build** refunds the newest job if there is room in storage. |
| Travel stops midway | An objective may have closed the destination. **Stop activity** interrupts travel, collection or capture. |
| The victory timer stays at zero | Check all rival assets on the ridge. A unit can prevent a win even when it cannot contest a capture. |

Allied players share access to controlled territory. Each player keeps a separate inventory and commands their own assets.

## Change the victory target

Open PowerShell in the developer kit's `bin` directory or in `build\windows-Release` after a [source build](Run.md). Choose unused names for the source file and export folder.

```powershell
.\sy.exe iron-basin-sample .\Basin.systrategy
.\sy.exe iron-basin-run .\Basin.systrategy
```

The reference script produces both carriers on tick 40. Kiln captures Crown Ridge on 150, completes an extractor on 210 and reaches 100 magnetite on 290. The qualifying tick counts toward the 20-tick hold, so Kiln wins on **tick 309**. Dredge has 140 magnetite but lacks the ridge.

Open `Basin.systrategy` in a text editor. Replace `gate 1 1 1 100` with `gate 1 1 1 75`. This lowers Kiln's threshold while leaving Dredge's target intact. Save the file, then run the commands below.

```powershell
.\sy.exe iron-basin-run .\Basin.systrategy
.\sy.exe strategy-kit .\Basin.systrategy .\Game.exe .\Basin-Release
```

Kiln should now win on **tick 289**, one delivery earlier. Choose **Open** in the lab to play the edited source. To try the export, open `Basin-Release\Game.exe`. Keep `game.systrategy` beside that executable.

### Keep scripted orders valid

The command-line runner and spectator mode execute all scripted orders. In a manual game, taking a role suppresses that crew's orders. If a rival's scripted collector is unavailable, the lab can substitute the first compatible local harvester. Other rival commands retain their exact IDs.

Changing starting assets, production order or build times can invalidate later actor IDs. Rerun the script after each change. The runner reports the first rejected tick, player and order sequence.

## Project format

Start with `SWITCHYARD-STRATEGY 1`. Use UTF-8 and one record per line. Put names in double quotes. Blank lines and lines beginning with `#` are ignored. IDs are positive integers scoped to each record type. All durations use simulation ticks.

| Record | Meaning |
|---|---|
| `name "Iron Basin"` | Scenario title |
| `resource ID CAPACITY "Name"` | Per-player storage limit |
| `player ID TEAM "Name"` | Commander and alliance |
| `stock PLAYER RESOURCE AMOUNT` | Starting inventory |
| `region ID OWNER CAPTURE_TICKS "Name"` | Sector and initial owner. Zero is neutral. |
| `prototype ID BUILD TRAVEL HARVEST CAN_CAPTURE "Name"` | Build, travel and harvest durations. Zero travel means stationary. Zero harvest disables collection. Only mobile types can capture. |
| `cost TYPE RESOURCE AMOUNT` | Cost per product. The producer charges all costs together. |
| `yield TYPE RESOURCE AMOUNT` | Maximum delivery per harvest cycle |
| `recipe PRODUCER_TYPE PRODUCT_TYPE` | Product the producer can build |
| `node ID REGION RESOURCE QUANTITY` | Finite deposit |
| `place ID PLAYER TYPE REGION` | Starting asset |
| `gate SIGNAL PLAYER RESOURCE MINIMUM` | Turn on the signal while the player's stock meets the threshold |
| `ticks LIMIT` | Command-line test limit. Use a clock rule for an in-game deadline. |
| `order TICK PLAYER SEQUENCE VERB ACTOR [TARGET]` | Action during the interval ending at TICK, starting at 1 |
| `objectives` | Follow with a complete [objective program](Rule-authoring.md) declaring the same players |

Set `CAN_CAPTURE` to 0 or 1. A `produce` order targets a prototype ID, `dispatch` a region ID and `collect` a node ID. The verbs `capture`, `stop` and `cancel` take no target.

For example, `order 1 1 1 produce 1 2` tells player 1's foundry, actor 1, to build prototype 2. Each producer has eight slots. Jobs finish in queue order. A 40-tick job started on tick 1 completes on tick 40.

The format supports up to 64 players, 64 resources, 1,024 regions, 256 prototypes, 4,096 deposits and 4,096 assets. The source file limit is 2 MiB.

## Integrate the simulation

The [strategy API](src/strategy.hpp) lives in `sy::strategy`. Load a definition with `load_strategy_file` or `parse_definition` and write it with `serialize_definition`. Construct a `StrategyWorld` with a validated definition. Submit orders, call `step()` and read the report and const snapshot.

Each tick follows this order.

1. Remove losses reported by the host. Process pending orders by tick, player and sequence.
2. Advance existing assets in ID order. Assign increasing IDs to newly built assets. They can work from the next tick.
3. Resolve contested sectors and claims.
4. Evaluate stock gates, occupancy, ownership and destruction through `sy::rules::Engine`. Claims and closures affect subsequent production and travel.

The snapshot includes pending orders, build queues, work counters, territorial claims and objective state. The [strategy tests](tests/strategy_tests.cpp) compare snapshots after a source round trip and reversed order submission. They also cover insufficient funds, refunds, finite deposits, simultaneous losses, team control and interrupted production.
