# Build and play a real-time strategy game

Start with **Sunward Front**, a four-chapter campaign with two bases, an ore economy and land, air and naval units. Use the first mission to learn the controls, then change a unit, set a victory condition and export your own game.

[First match](#play-glass-divide) · [Travel](#watch-a-unit-travel) · [Controls](#match-controls) · [Design](#design-a-level) · [Export](#publish-the-whole-game) · [Repeatable tests](#replay-a-test-battle)

## Play Glass Divide

1. Extract the Windows developer kit and run `bin\Switchyard.exe`. Choose **Base building → Create project** and enter a new folder name. To play the supplied copy, choose **Open game** and open `Games\Sunward Front\game.sycampaign`.
2. Select **Glass Divide → Test level**. The goal is to deliver **1,100 ore credits in 3 minutes 45 seconds**. The harvest counter tracks deliveries. You can spend credits without losing progress.
3. A Hauler starts selected. **Right-click a nearby amber ore field**. The first accepted move, attack, harvest, build or train order starts the solo clock. Watch the Hauler fill, unload at the Ore mill or Command post and head back for another load.
4. Press **T** and click **Hauler** to train a second worker. Click the production queue to find its Assembly bay. When the new worker emerges, select it and right-click another ore field. Press **G** to find your harvesters again.
5. Press **A** to select fighters. Right-click open ground near the ore route to protect the workers. When a rival comes into view, right-click it to focus fire. Press **Space** if you need time to give orders. Press it again to resume.

**Test level** starts the selected chapter with its briefing. Use **Play game** to begin at the title menu and follow the campaign. From **Edit level**, press **F5** to test the current map directly.

| Chapter | What wins it | Try this |
| --- | --- | --- |
| Glass Divide | Deliver 1,100 ore credits | Keep the route between the mill and the field clear. |
| The Ice Locks | Hold the central crossing for eight uninterrupted seconds within five minutes | Move a unit into the zone. Keep rivals out, or the timer resets. |
| Port Sable | Survive 70 seconds | Position Breakwater ships along the coast and use Skylarks to cover the bay. |
| Crown Ridge | Destroy every completed rival Assembly bay | Scout the enemy base, then send aircraft around its defenses. |

In every chapter, destroying all rival headquarters also wins. Losing your last headquarters ends the battle in defeat. If both sides lose their last headquarters in the same volley, the result is a draw.

## Watch a unit travel

In **Port Sable**, select a **Kite** near the base. Zoom in with the wheel and right-click a clear stretch of road beyond the **Strider**. The destination ring appears immediately. The Kite takes several seconds to get there, steering around the occupied cell. Keep it selected to see the dotted trail behind it.

![A selected Kite leaves a dotted trail as it moves around a stationary Strider in Port Sable](gallery/Port-Sable-travel.gif)

The dots show up to two seconds of actual movement. They appear at closer zoom levels for selections of up to eight units. A coral line marks an attack target. For a group move, each unit looks for a legal spot near the destination. Ground units need connected terrain, ships need water, amphibious units can cross the shore and aircraft can fly over obstacles.

At normal speed the simulation advances 20 times a second. The player draws intermediate positions between those updates. To watch a maneuver more closely, click the speed control once for **½×**. Further clicks switch to **2×** and back to **1×**.

If a unit stays still, check the clock and the message below the battlefield. After two seconds without progress a move order shows **Waiting for a route**. Check for a blocked road, water or a cliff. In **Move** mode, the rings show the formation's proposed landing cells. A valid landing cell can still be cut off from your unit. Press **C** to center on the selection. Try moving a single unit a short distance on clear terrain. A command can succeed for only part of a mixed group.

## Match controls

The interface starts at your Windows display scale, limited by the available window space. Press **Ctrl + Plus** or **Ctrl + Minus** to change the interface size and **Ctrl + 0** to reset it. Enlarge the window if the controls have no room to grow. Use the wheel over the battlefield to zoom the map independently.

| Input | Action |
| --- | --- |
| Left-click or drag a box | Inspect one object or select up to 32 friendly mobile units. |
| Shift-click or Shift-drag | Toggle one friendly unit or add a group. |
| Double-click a friendly unit | Select mobile units of its type in view. |
| Right-click the map | Move to ground, harvest ore with workers or attack a visible enemy. |
| **V**, **D** or **E**, then left-click | Explicitly move, attack or gather. Right-click or **Esc** cancels targeting. |
| **S** | Stop the selected units. |
| **A** / **G** / **Tab** | Select fighters, select harvesters or cycle completed factories. |
| **Ctrl+1–9** / **1–9** | Store or recall a squad. Recall it again to center the camera. |
| **B** / **T** | Open Build or Train. Scroll over the panel to see more choices. |
| **X** | Cancel the selected construction site or the newest job in a queue and refund its cost. |
| **C** / **H** / **F** | Center on the selection, return to headquarters or fit the map. |
| Arrow keys or middle drag | Pan. Use the wheel over the battlefield to zoom. |
| Minimap | Click or drag to look around. Right-click to send units there. |
| **Space** / **F6** / **F9** | Pause or resume, quicksave or load in solo play. A restored match opens paused. |
| **F1** / **M** | Open the match menu or toggle sound. Use **Leave match** to exit. |

**Manage a squad.** Select several units and hover over a portrait at the lower right to see health and activity. Click a portrait to select and center on that unit, or Shift-click to remove it from the squad. The numbered button cycles through larger groups.

**Build and train.** Hover over a disabled choice to see what it needs. Choose a building, then left-click visible open land near a completed friendly building. Hold **Shift** to place more. For ships, build a factory with one side touching water. A factory can queue eight jobs. Select a specific factory to train there, or use **T** while keeping your squad selected. If production stalls, check power and leave room around the factory exits.

**Play a duel.** Open the same standalone RTS map on both machines. On a trusted local network, use **Project → Host duel** and **Project → Join duel**. The second player replaces the computer. Both players aim to destroy all enemy headquarters. The match keeps running with the menu open. Pause, quicksaves and speed changes are disabled. See [saves and duels](Behaviors.md) for connection details and limitations.

## Design a level

From **Sunward Front**, choose a chapter and **Edit level → Edit bases and units**. To start a standalone battlefield, choose **Canvas → Project → New blank map**, paint the [terrain](Landscape.md) and click **Create RTS skirmish**. Width and height can each range from 6 to 256 cells.

1. **Choose what to keep.** **Clear map** removes placements and ore while keeping the roster. **Blank RTS** clears the types too. Both keep terrain and faction settings. **Defaults** replaces the skirmish setup. Use **Undo** to step back.
2. **Set the economy.** Name the two factions, set starting credits, choose fog of war and adjust build radius. The computer harvests, builds, replaces workers and attacks using its own budget. **AI attack group** controls how many fighters it tries to assemble.
3. **Create a roster.** Use **+ Type** or **Copy**. Choose a faction or share a type between sides. Set **Produced by** to a matching factory for each mobile unit. Use **Required building** for a technology requirement. The starter Strider, for example, needs an Assembly bay to produce it and an Ore mill to unlock it. Click **Update roster**.
4. **Give units distinct jobs.** Open **Model + AI** to choose a [model](Arsenal.md) and set [weapon, support, targeting, stance and movement](Behaviors.md). Try copying the Kite, giving the copy amphibious movement and testing both units at the same river.
5. **Place both bases.** Select an owner and a type, then choose **Place**. Give each side a headquarters, enough power and a route from a worker to ore. Add finite deposits with **+ Ore**. Right-click to inspect a placement. Use **Move**, **Erase** or **Set amount** to adjust it.
6. **Set the objective.** Open **Victory**. Keep headquarters destruction as the sole goal or add a way to win by holding a zone, delivering ore, evacuating units, surviving or destroying all enemies of a type. For an eight-second hold, set the zone center and radius, enter `160` for **Amount or ticks** and use `6000` for a five-minute deadline. A deadline of `0` turns the time limit off.
7. **Check and play.** Click **Check → Apply RTS**, then **Ctrl+S** on the canvas and **F5**. Check that both sides can gather, train and leave their bases. Validation catches missing references. A playtest reveals blocked crossings and unaffordable openings.

### Numbers and limits

| Setting | Meaning |
| --- | --- |
| Build time and weapon cooldown | 20 ticks equal one second at normal speed. Weapon range is in cells. |
| Movement speed | Mobile units accept 1–128, measured in 1/256 of a cell per tick. A speed of 32 gives 2.5 cells per second on a straight, unobstructed route. Buildings use zero. |
| Power | Positive values supply power. Negative values draw it. A shortage shuts down consumers. |
| Roster | Up to 256 types, 512 starting objects and 1,024 deposits per map. Each side can have up to 512 active objects. |
| Roles | Headquarters, generator, refinery, factory, harvester, fighter and turret. |

The RTS simulation uses two factions and one resource. It supports solo campaigns and standalone one-on-one duels. Co-op, tactical mission triggers, scripted waves and gameplay DLLs are outside this mode.

## Publish the whole game

Save the level and press **F2**. Use **+ Add level** to add chapters. **Share roster** copies type definitions to other RTS chapters by ID. Check that matching IDs mean the same thing in each chapter before sharing.

Edit the title menu, briefings and victory or defeat links in [Game Studio](Game-Studio.md). Test with **Play game**, then choose **Export game** in the game workspace. **Export level** on the canvas publishes only the current chapter. Keep the release folder together. If you distribute a ZIP, extract it before running `Game.exe`.

## Replay a test battle

For a small economy, open `examples\North Point\North Point.syd`. Each side has just a Yard, Motor works, Prospector and Searcher. The Yard accepts ore directly. Try training a second Prospector and protecting it with Searchers.

For a larger battle, **Project → New base-building RTS — Dust Meridian** gives you an eight-type starter. The editable example in `examples\Dust Meridian` adds a ninth type, the Trailbreaker, and changes deposits and budgets. Use the example with its matching `.sylook` and order files.

Run these commands from the root of the extracted developer kit in PowerShell to test the supplied battle and the four-chapter campaign.

```powershell
.\bin\sy.exe skirmish-test '.\examples\Dust Meridian\Dust Meridian.syd' '.\examples\Dust Meridian\Reinforce.orders'
.\bin\sy.exe game-test '.\Games\Sunward Front\game.sycampaign' .\proof\0.orders
```

With the unedited examples, Dust Meridian ends with `tick=1659 outcome=win checksum=2889722239` and Sunward Front ends with `campaign=victory`.

To compare Studio with a standalone export of the same map, run each executable with the same orders. Use full paths if the files are in separate folders. Wait for each process to finish and compare the tick counts, outcome and checksums in the two reports.

```text
Switchyard.exe "Dust Meridian.syd" --mission-test "Reinforce.orders" "studio.txt"
Game.exe --mission-test "Reinforce.orders" "player.txt"
```

### Write an order file

This opening from `Reinforce.orders` sends Hauler 9 to a deposit, queues another at factory 7 and places a Turbine. An order file can run for 1 to 24,000 ticks. List orders in tick order, starting at tick zero.

```text
SWITCHYARD-SKIRMISH-TEST 1
until 6000
harvest 0 9 17 29
train 0 7 5
build 0 2 11 21
```

Cells use zero-based coordinates. An **actor** is an individual object in the match. A **type** is an entry in the roster. Actor `0` for move or attack selects up to 32 fighters. Recheck IDs after changing starting placements or types.

```text
harvest tick hauler x y
build tick type x y
train tick factory type
move tick actor x y
attack tick actor target
stop tick actor
cancel tick actor
```
