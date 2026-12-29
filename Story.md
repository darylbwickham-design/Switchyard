# Story rules

[Studio guide](Game-Studio.md) · [Campaigns](Campaign.md) · [Tactical mission editor](Mission-editor.md)

A story rule connects an event to an action. For example, collecting a key can change an objective. Later, using a switch can check for the key, open a gate and display a message.

Open **Edit level → Edit level objects → Story rules** in a custom, adventure, settlement or turn-based level. A custom scene needs a leader and a reachable **Win** action to finish. An exit by itself has no effect. Other scene modes retain their built-in goals and limits. For an RTS level, use [Edit bases and units](Skirmish.md).

![Rules for a gate in The Beacon Isles, with the removal target highlighted on the map](gallery/story-editor.png)

## Make a locked crossing

This example starts from **Start blank** and uses one variable. `V0 = 0` means the key is missing, `V0 = 1` means the player holds the key and `V0 = 2` means the gate is open.

### 1. Lay out a bridge

1. Create a **9 × 6** blank project. Open **First steps → Edit level**. Coordinates start at `(0,0)`. Use **Inspect cell** on the terrain canvas to check positions.
2. Paint water down column `X = 4` except at `(4,2)`. That one dry cell is the bridge.
3. Open **Edit level objects**. Right-click the original player and marker to remove them. Use the existing types listed below. Select each type, open **Properties**, change its name and check the role. Then click its new cell to place it.

| Existing type | New name | Role | Cell |
|---|---|---|---|
| Player | Keeper | Leader | `(1,2)` |
| Pickup | Key | Collectible | `(2,1)` |
| Character | Switch | Resident | `(3,3)` |
| Scenery | Gate | Scenery | `(4,2)` |

Leave **Marker** unplaced. The gate blocks the only dry crossing.

### 2. Give the switch a condition

Open **Story rules**. Delete the original **Use object → Win** rule and choose **Objective**. Enter `Find the key`.

Choose **+ Add rule** for each row below, in order. Use **V0** for every row. Leave **Object type** on **Any type** and both event coordinates at `-1` unless a filter specifies otherwise. Set **Frequency** to **Once per level** except on row 2, which uses **Every time**.

| # | Event | Filter | Condition | Action | Message or objective |
|---:|---|---|---|---|---|
| 1 | Level start | Any | Always | Message | The bridge is locked. |
| 2 | Use object | Switch | Equal 0 | Message | Find a key. |
| 3 | Collect | Key | Always | Set variable to 1 | |
| 4 | Collect | Key | Equal 1 | Set objective | Try the switch |
| 5 | Use object | Switch | Equal 1 | Remove object at `(4,2)` | |
| 6 | Use object | Switch | Equal 1 | Add 1 to variable | Gate open. |
| 7 | Enter cell | Keeper at `(6,2)` | At least 2 | Win | Across safely. |

Use **Compare with** for the number in a condition. Use **Set or add amount** for the action's number. In row 6, choose **Add to variable** and enter `1`.

For row 5, set **Removal X** to `4` and **Removal Y** to `2`. You can also select the saved rule, choose **Pick removal** and click the gate on the preview. This changes the action to **Remove object**. For row 7, use **Pick event cell** and click `(6,2)` or enter the coordinates directly.

**Order matters.** Row 3 sets the variable before row 4 tests it. Row 5 removes the gate before row 6 changes the variable. Use **Earlier** and **Later** to move rules.

### 3. Play both sides of the condition

Choose **Apply** in the rules editor, then **Apply** in the level editor. Press **Ctrl+S**, then **F5** on the canvas.

1. Click the switch first. You should see *Find a key.* Try to cross. The gate should still block the path.
2. Collect the key. The objective changes to *Try the switch*.
3. Use the switch again. The gate disappears.
4. Click `(7,2)`. The win rule fires on the way through `(6,2)`, stopping travel there.

If the switch opens too early, check the event filters and the comparison on row 5. If it opens but the player cannot cross, confirm that the ground under the gate is dry.

### Optional command test

Save these lines as `crossing.orders` beside the new project's `game.sycampaign`. The chapter ID for a fresh blank project is `chapter1`.

```text
level chapter1
use 3 3
use 2 1
use 3 3
use 7 2
finish
```

From the developer kit root, replace `Crossing` with your project folder.

```powershell
.\bin\sy.exe game-test .\Crossing\game.sycampaign .\Crossing\crossing.orders
```

Look for `v0=2`, then `outcome=win` and `campaign=victory`. This test assumes the project still has just one chapter.

## Remember choices across chapters

| Variables | Lifetime | Example |
|---|---|---|
| V0–15 | Reset on entry or retry | A puzzle key or turn count |
| V16–31 | Saved on chapter victory and restored with the campaign checkpoint | An alliance, conversation or reward |

All variables start at zero in a new game. On victory, campaign variables carry into the next scene before **Level start** fires. A loss or early exit discards the current attempt's changes. RTS and tactical mission chapters preserve the values without reading or changing them.

To see this in **The Beacon Isles**, use **Play game** and talk to the keeper in **Low Tide**. The conversation gives you a guild token and sets V16 to 1. Finish the chapter. Speak to the keeper in **Twin Lanterns** to earn 50 coins. Start a new game and skip that first conversation to compare outcomes. **Test level** and **F5** on the canvas start with no prior choices.

## Event reference

| Event | When it fires |
|---|---|
| Level start | After placement and the initial census. Ignores type and cell filters. |
| Use object | After selecting or interacting with a reachable object, including a town inspection. |
| Enter cell | On each step of the active player's route. The type filter matches the moving actor. |
| Build | After a town building is placed and paid for. |
| End turn | After the economy or opponent acts. Ignores type and cell filters. The `next` command also advances a custom turn without a default deadline. |
| Defeat | When a combatant dies. The filter matches the defeated unit and its location. |
| Collect | When a collectible or healing spring is consumed, before **Use object**. |
| Clear site | After demolition. The command `build -2 X Y` clears an eligible town building. |

## Rule limits and file format

- A scene holds up to 256 rules. They run from top to bottom. Each matching rule sees changes from earlier rules on the same event. A one-time rule is consumed only when its condition succeeds. **Win** or **Lose** ends processing immediately.
- Both type and cell filters must match if set. In the file, type `-1` means any type and cell `(-1,-1)` means any cell. **Any cell** clears an event location in the editor.
- Conditions are **Always**, **Equal**, **Not equal**, **Less than** and **At least**. Set and add actions change the same variable used for the comparison. Variables stay between −1,000,000 and 1,000,000. **Add to budget** accepts a signed amount and keeps the balance between zero and 1,000,000.
- **Set objective** requires text. Every action can carry a message. If several actions supply text, the last one appears. Messages and objectives each allow 128 UTF-8 bytes.
- **Remove object** clears the target cell and its movement obstruction. It leaves leaders, companions, town halls and empty cells unchanged. It does not generate extra defeat, collection or clearing events.

The `.syd` file stores custom and scripted scenes as scene version 2. Other scenes without an authored objective or rules retain version 1. [Story tests](tests/story_tests.cpp) cover the crossing, timed outcomes, settlement events, incompatible data and save/load checks. [Campaign tests](tests/realm_tests.cpp) cover the guild token and checkpoint compatibility.
