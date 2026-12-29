# Write and test objective rules

An objective program watches a match one tick at a time. It can award victory, keep score, mark a region closed or change its owner. Use the same program with a short test sequence, a recorded mission or a live tactical campaign chapter.

[First rule](#change-a-flood-delay) · [Worked example](#build-a-contested-extraction-zone) · [Syntax](#rule-reference) · [Campaign bindings](#connect-a-program-to-a-campaign) · [Replays](#score-one-replay-two-ways) · [Native conditions](#add-a-native-condition) · [C++](#embed-the-workbench)

## Choose the right tool

| Goal | Use |
|---|---|
| Draw areas, spawn a squad or display a tactical objective | [Mission editor](Mission-editor.md) |
| React to a conversation, object or party choice | [Story rules](Story.md) |
| Set an RTS victory condition | [Skirmish designer](Skirmish.md) |
| Write a tactical scoring program, bind it to a chapter or call a C++ condition | **Rule workbench** and [campaign designer](Campaign.md) |
| Drive a standalone sector economy | The `objectives` section of an [Iron Basin](Strategy.md) project |

## Change a flood delay

1. From the Studio canvas choose **Project → Rule workbench → Extraction**.
2. Click **Validate**, then **Run fixture**. Look for **Flood low road** at tick 1,600.
3. Find `rule 2 20 400 1 "Flood low road"`. Change `400` to `240` and run the fixture again.
4. The pump loses power after 1,200 ticks. At 20 ticks per second the flood now begins at tick 1,440, or 72 seconds into the match. Drainage still completes at tick 2,100.
5. Use **Undo applied** to revert the validated change or **Save** to keep the edited program.

**Run fixture** supplies built-in sample inputs for up to 12,000 ticks. It holds signal 1 on, switches signal 2 off and on again, and places one unit of the first player in each region. Use the command line to supply different events or test against a recorded match.

### Generate editable examples

For the PowerShell examples below, open the developer kit's `bin` directory or `build\windows-Release` after a [source build](Run.md). Choose an unused folder for `objectives`.

```powershell
.\sy.exe rules-examples .\objectives
.\sy.exe rules-validate .\objectives\extraction.syrules
.\sy.exe rules-trace .\objectives\extraction.syrules
.\sy.exe rules-trace .\objectives\territory.syrules
```

Each example has three files with a common base name. The `.syrules` file contains the program, `.sytrace` supplies timed inputs and `.sybind` maps objectives to a tactical world.

| Unedited example | Expected trace |
|---|---|
| Extraction | Road closes at 1,600 and reopens at 2,100. Player 1 wins at 10,800. |
| Territory | Amber takes the relay at 60. Blue takes it at 200 and wins at 280. |

The two examples use different input traces. To try a second trace without renaming a file, supply its path after the program name in `rules-trace`.

## Build a contested extraction zone

Player 1 needs two friendly units and no enemy units in region 10 for five seconds. Player 2 wins if the rescue vehicle is destroyed, even on the last tick of the evacuation.

Save this program as `convoy.syrules` in your command directory.

```text
SWITCHYARD-RULES 1
player 1
player 2
region 10
entity 7
rule 1 10 0 0 "Rescue vehicle lost"
  if destroyed 7 1
  do finish 2
end
rule 2 20 100 0 "Convoy extracted"
  if occupancy 10 1 ge 2
  if occupancy 10 2 eq 0
  do finish 1
end
```

Save the input below beside it as `convoy.sytrace`.

```text
SWITCHYARD-TRACE 1
ticks 200
0 occupancy 10 1 2
50 occupancy 10 2 1
80 occupancy 10 2 0
```

```powershell
.\sy.exe rules-trace .\convoy.syrules
```

Player 2 contests the zone after 50 ticks. The hold resets. When the enemy leaves after 80 ticks, the next 100 intervals count toward victory. Player 1 wins on **tick 180**.

Append `179 destroy 7` to `convoy.sytrace` and repeat the command. Player 2 now wins on **the same tick**. The loss rule runs first because 10 is a lower priority number than 20.

## Rule reference

Begin with `SWITCHYARD-RULES 1`. Write one declaration, condition or action per line. Blank lines and lines starting with `#` are ignored. IDs are positive integers within their own categories, so region 1 and player 1 can coexist.

Declare state using `player ID`, `entity ID`, `region ID`, `signal ID INITIAL_FLAG` and `counter ID INITIAL MAXIMUM`. Flags are 0 or 1. Comparisons are `eq` for equal, `lt` for less than and `ge` for at least.

Each rule starts with `rule ID PRIORITY DELAY COOLDOWN "Label"` and closes with `end`. A program may contain 1–256 rules. Each rule needs 1–16 conditions and 1–16 actions.

- Lower priority numbers run first. Ties use ascending rule ID.
- All conditions must hold for the full delay in ticks. A false condition resets the timer. Zero delay fires on the first matching tick.
- Zero cooldown fires once per match. Positive cooldown sets the minimum gap between firings. A rule can run at most once per tick.
- Actions run in written order. A later rule can see earlier actions on the same tick. An earlier rule must wait until the next tick to see a later change.
- A finish action ends evaluation immediately and freezes the result.

### Conditions

| After `if` | Meaning |
|---|---|
| `clock ge 1200` | At least 1,200 intervals have elapsed |
| `counter 3 ge 100` | Counter 3 has reached 100 |
| `signal 2 0` | Signal 2 is off |
| `owner 4 2 1` | Player 2 owns region 4. A final 0 inverts this test. |
| `occupancy 4 2 ge 3` | Player 2 has at least three units in region 4 |
| `destroyed 7 1` | Bound entity 7 has been destroyed |
| `blocked 4 0` | Region 4 is open |

### Actions

| After `do` | Result |
|---|---|
| `signal 2 1` | Turn on signal 2 |
| `set 3 12` | Set counter 3 to 12 |
| `add 3 -4` | Subtract four from counter 3. Values stay between zero and the declared maximum. |
| `block 4 1` | Mark region 4 closed. Zero reopens it. |
| `claim 4 2` | Give region 4 to player 2. Zero clears ownership. |
| `finish 2` | Award victory to player 2. Zero means a draw. Put this action last. |

### Trace timing

A trace row starts with elapsed ticks, beginning at zero. A change stamped 100 applies during the interval ending at 101. Follow the timestamp with `signal ID FLAG`, `destroy ENTITY`, `owner REGION PLAYER` or `occupancy REGION PLAYER COUNT`.

A trace occupancy count persists until the next change. A C++ host supplies a complete count each tick. Missing entries in a live census count as zero.

## Connect a program to a campaign

Use a tactical map without a separate visual mission program. Saving a rule file in the workbench leaves the current map unchanged until you attach the rules to a chapter.

1. Open **Story and branches** in the game workspace. Select a tactical chapter.
2. Choose **Edit rules** or select a saved `.syrules` file. Set **Winning player ID** to the player whose victory should follow the win branch.
3. Choose **Edit bindings**. For the convoy example, link entity 7 to the rescue vehicle, assign the participating units to players 1 and 2, and add the extraction cells to region 10.
4. Choose **Check**, then **Save and link**. In the campaign designer choose **Check files**, then **Save**.
5. Play the chapter through the [campaign](Campaign.md) and verify both endings. Run the exported campaign too. A standalone map test has no campaign file from which to read those links.

The program needs a finish action. The campaign maps the winning player to success, another winner to defeat and a draw to timeout. A live tactical campaign blocks the union of cells in closed regions. Opening one region still leaves any overlapping closed area in force.

### Binding file reference

Start a `.sybind` file with `SWITCHYARD-BINDINGS 1`. Each row refers to IDs from the program and the saved map.

| Binding | What it reads |
|---|---|
| `feed 2 2` | Signal 2 is on when every bit of feed mask 2 was powered during the interval. Masks range from 1 to 7. |
| `entity 7 6` | Objective entity 7 tracks destruction of map unit 6. |
| `unit 6 2` | Count map unit 6 for player 2. This affects scoring only. |
| `cell 10 24 9` | Include cell (24, 9) in region 10. Repeat for each cell. |
| `owner 10 6` | Give region 10 to the player mapped to unit 6 while it lives. Otherwise the region is neutral. |

A bound owner is read again each tick and can override a scripted claim. Map unit IDs can refer to starting actors or scheduled reinforcements. Recheck bindings after replacing units or changing the map.

## Score one replay two ways

Generate a fresh mission and a replay using the same build. Use the sample programs from [Generate editable examples](#generate-editable-examples).

```powershell
.\sy.exe sample .\yard.syd
.\sy.exe trace .\yard.syd .\yard.syreplay
.\sy.exe rules-world .\yard.syd .\objectives\extraction.syrules .\yard.syreplay
.\sy.exe rules-world .\yard.syd .\objectives\territory.syrules .\yard.syreplay
```

Extraction gives player 1 the win at tick 10,800. With those same moves, Territory awards player 2 the relay at 161 and victory at 241. Both runs verify the original world at tick 10,800.

The replay observer loads the matching `.sybind` and evaluates objectives after each interval. Its alternate scoring leaves the original movement and damage intact. It checks the final world checksum even if the alternate outcome occurs early.

## Add a native condition

A predicate is a read-only yes-or-no question implemented in code. This [sample DLL](sdk/examples/interval_rule.cpp) counts pulses on ticks 3, 23 and 43. A second condition awards victory when the third pulse arrives while signal 2 is active.

Save this program as `pulse.syrules`.

```text
SWITCHYARD-RULES 1
player 1
signal 2 1
counter 7 0 3
rule 1 10 0 1 "A pulse every second"
  when external sample.interval.every 20 3
  do add 7 1
end
rule 2 20 0 0 "Third gated pulse wins"
  when external sample.interval.gated 2 7 3
  do finish 1
end
```

**Only load DLLs you trust.** They run inside the host process. From the developer kit's `bin` directory, run the following command. From a source build, use `.\sdk\interval_rule.dll` for the DLL path.

```powershell
.\sy.exe rules-plugin-run .\pulse.syrules ..\sdk\bin\interval_rule.dll 60
```

Expect 43 completed ticks and winner 1. In the workbench, use **Load predicate DLL** to run the same program. Attach the DLL separately with **Add trusted DLL** in the campaign designer to include it in the export. See the [campaign example](Campaign.md#advanced-example-with-a-native-plugin) for an end-to-end test.

Predicate IDs contain two or more dot-separated components with a combined limit of 88 ASCII characters. Each component may contain lowercase letters, digits, underscores and hyphens. A call accepts up to eight signed integer arguments. Conditions run in source order and stop at the first false result.

### Supply a C++ predicate

Parsing, editing and serializing a rule program do not load native code. To execute an external condition, construct the engine with an `ExternalPredicate`. Here `modules` is a `sy::RulePluginHost` that has loaded the sample.

```cpp
auto evaluate = [&modules] (std::string_view id, std::span<const int> args,
                            const sy::rules::State& state) {
    return modules.evaluate(id, args, state);
};
sy::rules::Engine match(program, evaluate);
```

Keep the provider alive for the lifetime of the engine. A plain C++ function can use the same callback signature. A DLL uses the [rule plugin interface](sdk/switchyard/rule_plugin.h).

Return false when a valid condition is unmet. Throw from the C++ provider for an unknown ID or invalid arguments. A DLL returns an ABI error code. The engine reports the rule, tick, predicate and cause, then discards the attempted tick. Correct the input and retry. Keep predicates deterministic and free of side effects because the engine can roll back only its own state.

## Embed the workbench

Use [rule_workbench.hpp](src/rule_workbench.hpp) to embed the editor. `Workbench::apply` validates a change. An invalid edit returns a diagnostic and retains the previous program. Undo and redo keep 32 revisions. A preview from `play()` keeps the program it started with until `stop()` or a fresh `play()`.

Saving through the workbench preserves comments. `save_program_file` produces a canonical program sorted in execution order. For replay analysis call `sy::rules::trace_world(rules_file, project, replay_file, output_stream, error)`.

Use a separate objective engine for each match. Sample power feeds before the interval and read damage and positions after it.

```cpp
const auto feeds = session.snapshot().feeds;
session.step();
auto effects = sy::rules::step_world(objectives, session.snapshot(), links, feeds);
```

The adapter rejects skipped or repeated ticks while a program is running. Read `state().progress` for timers and firing counts. A custom host decides how to present effects, apply terrain changes and replicate accepted commands.
