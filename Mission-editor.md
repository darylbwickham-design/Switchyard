# Build a tactical mission

[Play Relay Crossing](#play-relay-crossing) · [Create objectives](#give-the-mission-an-ending) · [Trigger reference](#connect-events-to-actions) · [Squads and routes](#send-a-squad-along-a-route) · [Test an export](#compare-studio-and-the-exported-game)

Use the mission editor for tactical maps with timed reinforcements, patrols, escorts or extraction zones. From the game workspace choose **Canvas**, then **Project → Mission editor** on a tactical map.

For a party, settlement, turn-based or custom level, open [Story rules](Story.md). For a base-building RTS map, choose [Edit bases and units](Skirmish.md). These modes use separate editors.

## Play Relay Crossing

Choose **Project → New Relay Crossing mission**. The example opens in the mission designer.

1. Under **Objectives**, read the briefing. The player initially sees only **Activate the west relay**. Under **Triggers**, select **Relay handshake** to inspect the actions that open the crossing.
2. Select **Check** and **Apply mission**. Back on the canvas, use **Save as** to write the map to disk.
3. Press **F5**. Select the walker at `(4,11)` and right-click the west concrete pad at `(7,11)`. Hold the pad for two seconds.
4. Send the walker to the east pad at `(27,11)` before the 55-second extraction deadline. Destroying the patrol is optional.
5. Use **Mission briefing** to review the visible objectives. Press **Space** to pause solo play and select **Step** to advance one tick. Choose **Stop test** to return to editing.

### Make your first change

Open **Project → Mission editor → Triggers**. Select **Relay handshake** and click **WHEN**. Change **Hold time in seconds** from `2` to `4`. Choose **Save event**. In **Objectives**, update the relay description to match the new time. Select **Check**, then **Apply mission**, and save the level.

Play again. Leave the pad before four seconds have passed, then return. The timer should restart.

## Give the mission an ending

1. In **Objectives**, enter the opening instructions in **Mission briefing**.
2. Choose **+ Objective**. Give the task a title and a description. Choose **Primary objective** or **Optional objective**, then **Visible at start** or **Hidden at start**.
3. Use **Show objective** to reveal a task later. **Complete objective** and **Fail objective** set final states. Later actions cannot reverse those states.
4. Create a trigger with **All required objectives complete** as its event and **Victory** as its action. This event checks every primary objective, including hidden ones. It ignores optional tasks.
5. Add **Time reached** with **Defeat** to set a failure deadline before the map's own time limit.

Completing a task does not award victory by itself. If no outcome fires before the map deadline, the mission times out. Relay Crossing uses a 55-second defeat trigger and a 60-second map limit.

## Connect events to actions

Open **Triggers**, choose **+ Trigger**, name it and edit **WHEN**. Save each row before leaving it. **Back to trigger** discards an unfinished row.

| Part | What to set |
|---|---|
| **WHEN** | The event that makes the trigger eligible. |
| **IF** | Use **+ Condition** for each additional requirement. All conditions and the event must be true together. |
| **THEN** | Add at least one action with **+ Action**. Use **Up** and **Down** to set the order. |

### Available events and conditions

| Group | Choices |
|---|---|
| Clock | Mission starts, Time reached |
| Region | Allies in region, Enemies in region, Region clear of enemies |
| Unit or squad | Unit destroyed, Squad reached route end |
| Progress | Objective complete, Objective failed, All required objectives complete |

**Mission starts** stays eligible from the first update onward. Additional conditions can make it wait. A hold time of zero activates immediately on a qualifying tick. A positive time requires consecutive qualifying ticks. The simulation runs at 20 ticks per second and accepts time increments of 0.05 seconds.

### Available actions

| Group | Choices |
|---|---|
| Objectives | Show objective, Complete objective, Fail objective |
| Movement | Block region, Open region, Assign route, Stop squad route |
| Reinforcements | Spawn wave |
| Feedback and outcome | Show message, Victory, Defeat |

Triggers fire once in list order after movement and combat. Later triggers see objective changes from earlier ones in the same tick. A victory or defeat ends evaluation after that trigger's actions. Move the intended winner earlier if both outcomes could fire together.

A mission supports 64 regions, 32 objectives and 96 triggers. A trigger supports 12 additional conditions and 1–16 actions. **Check** validates references and warns about a missing ending. Play both routes to verify that each ending can actually occur.

## Draw a region and pick a target

Choose **+ Region**, enter a name and select **Draw region**. Drag between opposite corners. Both end cells belong to the rectangle. Drag again to redraw the selected region. To keep it and create another, choose **+ Region** first.

**Open region** lifts that rectangle's movement block. Water, elevation and other overlapping blocks still affect travel. Use the wheel to zoom, middle-drag to pan, **Fit map** for an overview and **Find** to center a selection.

Use **Pick unit** or **Units / waves** to select a target. The list includes starting placements, timed arrivals and trigger-only waves. In Relay Crossing, patrol `#9` can be targeted before arrival. Waiting to spawn does not count as destroyed.

## Add a reinforcement

Place starting units on the terrain canvas. For arrivals, open **Project → Mission settings and waves**. Choose **Hostile vehicle** or **Hostile walker**, then enter a dry **Cell X** and **Cell Y**. Each wave entry represents one actor.

- **Timed arrival** — Enter **Time (sec)** before the map deadline and choose **Add wave**.
- **Triggered arrival** — Select **Trigger only** and choose **Add wave**. After applying the wave settings, add a **Spawn wave** action in the mission editor and select the wave by ID. The unit deploys on the next tick. Each wave can deploy once.
- **Change an arrival** — Select the existing row and use **Update wave** to preserve its ID. Remove or redirect references before deleting an arrival.

## Send a squad along a route

Choose **Project → New Canyon Escort mission** for a worked example. Move the scout onto the west relay. The gate opens, two escorts depart and an enemy vehicle starts a looping patrol. Select an escort to see its remaining waypoints. A manual order overrides that unit's route.

1. In **Squads**, create and name a squad. Pick a mobile unit on the map or choose one under **Units / waves**, then select **+ Selected unit or wave**. A squad can include a reinforcement before it spawns.
2. In **Routes**, create and name a route. Choose **Place waypoints** and click dry cells in travel order. Use **Find**, **Move up**, **Move down** or **Remove waypoint** to adjust the list.
3. Choose **Once** to hold the final point or **Loop** to return to the first point.
4. In **Triggers**, add **Assign route**, then select the squad and route. A trigger can spawn a wave and assign its route together.
5. Use **Squad reached route end** to advance when the surviving members finish a one-way route. **Stop squad route** cancels scripted travel or station holding.

A squad holds up to 32 members and a route holds up to 32 waypoints. Leave room near narrow crossings. **Check** locates disconnected waypoint pairs caused by permanent water or elevation. This static test ignores gates, flooding and traffic.

Run `sy route-check <project.syd>` from a build script for the same check. A gap prints the affected route and waypoint coordinates and returns exit code 1.

During play, drag to select multiple units. Hold **Shift** to add units, use **Ctrl+1–9** to assign groups, then **1–9** to recall them. Right-click to spread the selection across nearby positions. **S** stops movement. On evacuation maps, unassigned keys **1–3** switch power circuits.

## Save and publish

**Apply mission** updates the in-memory map. Save the map to store its mission in the `.syd` file. **Use built-in mission** removes the visual mission after confirmation and restores the map's original win condition.

- **Standalone** — Export the current map to a folder or choose **Project → Export Windows ZIP**. Numbered builds appear under `exports` beside the saved map. Extract the ZIP before starting `Game.exe`. Keep all release files together. `Play.txt` contains the briefing and starting objectives.
- **Campaign** — Import the saved `.syd` in [Story and branches](Campaign.md). Leave **Rules** and **Bindings** empty. A visual mission and an external `.syrules` program cannot both control the same map.

Project formats 4–6 store actor IDs and the highest reserved ID. Deleting an actor leaves its ID reserved. Inserting an earlier wave leaves existing references intact. Studio also reads formats 1–3. Conversion assigns wave IDs in arrival order, using original file order to break ties.

Use matching versions of Studio and the player for maps with squads and routes. Saved tactical games and replays include route progress.

## Compare Studio and the exported game

Run these PowerShell commands from the developer kit's `bin` directory or a Release build directory containing `sy.exe`, `Switchyard.exe` and `Game.exe`. Use a writable directory and new names for all outputs. This test uses a fresh Relay Crossing starter with the original two-second hold.

```powershell
.\sy.exe template relay-crossing .\Relay.syd
if ($LASTEXITCODE) { throw 'Choose unused project and look filenames.' }
.\sy.exe validate .\Relay.syd
if ($LASTEXITCODE) { throw 'Project validation failed.' }
.\sy.exe export .\Relay.syd .\Game.exe .\RelayRelease
if ($LASTEXITCODE) { throw 'Export failed. Check that the release folder is new.' }

@'
SWITCHYARD-MISSION-TEST 1
until 1200
move 1 1 7 11
move 120 1 27 11
'@ | Set-Content -LiteralPath .\cross.orders -Encoding ascii

$run = @{
    WorkingDirectory = $PWD.Path
    WindowStyle = 'Hidden'
    Wait = $true
    PassThru = $true
    ErrorAction = 'Stop'
}
$studio = Start-Process .\Switchyard.exe @run -ArgumentList '.\Relay.syd --mission-test .\cross.orders .\studio.txt'
$player = Start-Process .\RelayRelease\Game.exe @run -ArgumentList '--mission-test .\cross.orders .\player.txt'
if ($studio.ExitCode -ne 0 -or $player.ExitCode -ne 0) { throw 'Read the mission reports for errors.' }
$studioHash = (Get-FileHash -LiteralPath .\studio.txt).Hash
$playerHash = (Get-FileHash -LiteralPath .\player.txt).Hash
if ($studioHash -ne $playerHash) { throw 'Studio and player reports did not match.' }
Get-Content -LiteralPath .\studio.txt
```

Both reports should match byte for byte. The standalone player reads `game.syd` beside its executable. The unmodified starter and these orders produce these events.

| Tick | Expected event |
| --- | --- |
| 1 | Region 2 closes the crossing. |
| 76 | The relay opens region 2. |
| 77 | Reinforcement 9 arrives at `(23, 11)`. |
| 228 | Patrol 9 is destroyed. |
| 468 | All three objectives are complete and the outcome is `win`. |

To check the loss route, remove both `move` lines from `cross.orders` and repeat the two launches and comparison. Expect `tick=1100 outcome=loss`. The gate stays closed and the patrol never arrives.

### Orders and reports

Use the two header lines shown above and a limit of 1 to 24,000 ticks. Order ticks start at zero, must be in nondecreasing order and must be below the limit. A command at tick `N` runs after `N` completed ticks, before the next simulation step. Use up to 4,096 orders. A line starting with `#` is a comment.

```text
move   <tick> <actor-id> <x> <y>
attack <tick> <actor-id> <target-id>
repair <tick> <actor-id> <target-id>
stop   <tick> <actor-id>
```

`--mission-test` starts a new run. Its report records triggers, objective changes, blocked regions, reinforcements, destroyed units and messages. The last lines show final objective states, tick, outcome and checksum.

**Check the outcome as well as the exit code.** A successful test process can report `win`, `loss`, `timeout` or `playing`. The last means the test reached its tick limit while the mission was still in progress.
