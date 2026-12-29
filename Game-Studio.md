# Create a game in Switchyard Studio

Build a two-chapter game, add a title screen and export it for Windows. You can follow this walkthrough without writing code.

[First game](#make-your-first-game) · [Choose a starter](#choose-a-starter) · [Level editors](#choose-the-right-level-editor) · [Playtesting](#test-the-right-thing) · [Command line](#create-and-verify-a-sample-in-powershell)

## Before you start

- **Developer kit** — Extract the ZIP to a writable folder on Windows x64. Run `bin\Switchyard.exe`. The kit includes editable projects under `Games`.
- **Source checkout** — Follow the [Windows build guide](Run.md). A Release build puts the editor in `build\windows-Release\Switchyard.exe`. You can create any of the six starters directly in Studio.
- **Player bundle** — To play a published game, extract its entire folder and run `Game.exe`. Use the developer kit or a source build to edit games.

Studio opens in the game workspace. If you see a terrain canvas, press **F2**.

The workspace and scene player follow the Windows display scale. Press **Ctrl + Plus** to enlarge the interface, **Ctrl + Minus** to reduce it or **Ctrl + 0** to reset it. The layout keeps enough room for the controls. Maximize the window to allow larger sizes.

![The Meridian Passage in Studio, showing five chapters, the selected map, its briefing and the two outcome links](gallery/game-workspace.png)

## Make your first game

### 1. Start with one playable level

1. Choose **Start blank**. Set the width to `24` and height to `16`. Each dimension can range from 6 to 256 cells.
2. Enter a new folder name, such as `First Crossing`, in a writable location. Studio creates the folder, a `game.sycampaign` file, a menu and a level called **First steps**.
3. Select **First steps** and choose **Edit level**. Press **F5**. Click the marker to send the player to it. The starting rule ends the level when the player uses that marker.
4. Choose **Continue** to return to the editor. You now have a playable starting point.

### 2. Change the route

1. Choose **Terrain library**. Select a road surface and click **Use surface**. Paint a short path between the player and marker.
2. Choose **Edit level objects**. Select **Scenery** and click empty land beside the path. Right-click an object to remove it.
3. Select **Marker**, click **Choose model**, type `4605` and press **Enter**. The marker now looks like a lighthouse.
4. Open **Story rules → Objective** and enter `Reach the lighthouse`. The existing **Use object** rule still refers to the marker type, so it still wins the level.
5. Choose **Apply** in the rule editor, then **Apply** in the object editor. Press **Ctrl+S** on the canvas, then **F5** to try the new route.

**Apply** passes a change back to the enclosing editor. **Ctrl+S** on the canvas writes the level to disk. Save before testing the whole game.

### 3. Link a second chapter

1. Press **F2**. Select **+ Add level → Settlement**.
2. Open **Story and branches**. Select **First steps**. Set its briefing to `Reach the lighthouse to claim a charter for the new town.`
3. Check that **After victory** points to **Founders Bend**. Leave **After defeat** pointing to **First steps** for a retry.
4. Select **Founders Bend**. Check that victory ends the campaign. Select **Check files**, then **Save** and **Close**.

When the previous last chapter has no victory destination, Studio links it to the new level. If it already has a destination, choose the new route yourself. The [campaign guide](Campaign.md) explains retries, alternate paths and checkpoints.

### 4. Test the title menu and publish

1. Select **Title menu**. Edit the title or enter `{game.title}` to use the campaign title. Enable **Level backdrop** to display the opening map. Keep the **New game** button connected to the **Single player** action.
2. Choose **Save and close**, then **Play game**. Start a new game, visit the lighthouse and check that the next briefing opens. In the town, place cottages, orchards and parks, then press **Space** to advance a month.
3. Return to the game workspace and choose **Export game**. Choose an unused release folder. Run its `Game.exe` to check the title, briefing and transition on the published copy.

Share the entire release directory or a ZIP of it. Keep the editable project folder for future revisions. **Export level** on the canvas publishes just the current level.

## Choose a starter

Select a template and choose **Create project** for a fresh copy. To inspect a project in the developer kit, choose **Open game** and select `Games\<title>\game.sycampaign`.

| Game | Chapters | What to try |
|---|---:|---|
| Sunward Front | 4 | Select a hauler and right-click ore. Later operations involve holding a crossing, defending a harbor and destroying a factory. |
| The Last Survey | 3 | Speak to the keeper, collect three sunstones and visit the gate. Edit a resident's dialogue or move a healing camp. |
| River Charter | 3 | Balance housing, food and public parks. Build within five cells of a town site. Right-click a building to recover half its cost. |
| Cold Signal | 3 | Spend six actions per ally each turn. Movement costs one per cell, firing costs two and **Space** ends the turn. |
| The Meridian Passage | 5 | Follow a party adventure into a settlement, a turn-based encounter and two real-time battles. |
| The Beacon Isles | 3 | Ask the keeper for a clue, find the key, turn the wheel and reach the lighthouse. Check how a conversation changes the next island. |
| Amber Crossing | 4 | Open the extra project generated by the [Forge extension](sdk/README.md). The levels remain editable without the authoring DLL. |

## Choose the right level editor

| Goal | Where to work |
|---|---|
| Paint, copy or resize a map | **Edit level → Terrain library** or **Project → Resize map**. See [terrain and stamps](Landscape.md). |
| Place actors or buildings in a scene | **Edit level objects**. See [models and loadouts](Arsenal.md). |
| Create a puzzle, track choices or update an objective | **Edit level objects → Story rules**. Try the [locked crossing tutorial](Story.md). |
| Design an RTS economy or army | **Edit bases and units**. Use **Model + AI** for [unit behavior](Behaviors.md) and **Victory** for [RTS goals](Skirmish.md). |
| Script a tactical escort or extraction | Open a tactical map on the canvas, then **Project → Mission editor**. See [tactical missions](Mission-editor.md). |

Adventure, settlement, turn-based and custom levels use the scene editor. A scene allows up to 256 types and 4,096 placed objects. Choose a type to place it. Click an existing object to select its type. **Properties** changes every instance of that type. Use **+ Type** to make an independent copy. **Level settings** changes the target, starting funds and turn or month limit.

In the object editor, use **Ctrl+Z** to undo. The mouse wheel zooms over the map and scrolls over the type list.

**Share roster** copies type definitions to other chapters of the same mode. RTS types match by ID. Scene types match by list position. Check that corresponding entries represent the same objects before sharing. Studio writes new map files and keeps the earlier files. Repeat the command when you want to distribute later changes.

## Play a scene

In adventure, custom, settlement and turn-based levels, hover over the map to preview a route, action cost or building site. Click to act. Use the [RTS guide](Skirmish.md) for army controls.

| Control | Effect |
|---|---|
| Wheel, middle-drag or arrows | Zoom with the wheel. Pan by dragging or using the arrow keys. |
| **F** or **H** | Fit the map or return to your party. |
| **Tab** or a party portrait | Cycle allies or focus an ally. |
| **1–9** | Select a visible party member or construction card. |
| **Shift** + click | Target the ground behind a tall sprite. |
| Click a **Nearby** or **Enemies** card | Center the view on that object without spending an action. These cards appear in larger windows. |
| Click during travel | Queue one follow-up destination. |
| **Enter** | Skip the travel animation or continue from the result screen. |
| **Space** | Advance a month or end a turn when the level offers that action. |
| **Esc** | During travel, clear the queued destination and finish the current animation. At rest, open or dismiss the leave prompt. |

## Test the right thing

| Command | Starting point | Best for |
|---|---|---|
| **F5** on the canvas | Current level, including applied edits | A placement, path or rule |
| **Test level** or **F5** in the game workspace | Selected saved chapter and its briefing | A branch or retry |
| **Play game** | Title menu and opening chapter | Earlier choices that affect later scenes |
| Published `Game.exe` | Exported data and player checkpoints | Distribution and resume behavior |

A game can contain up to 64 chapters. Campaigns are single-player. A standalone RTS level can host a [two-player duel](Behaviors.md).

Custom levels use the existing grid movement and interaction model. Rules can record choices across chapters. Full inventories, squad state and population reset on entry. A new simulation model or physics system requires C++ changes.

## Create and verify a sample in PowerShell

From the root of the extracted developer kit, choose new folder names for `Puzzle` and `Player`.

```powershell
.\bin\sy.exe new-game 5 .\Puzzle
.\bin\sy.exe campaign-check .\Puzzle\game.sycampaign
.\bin\sy.exe game-test .\Puzzle\game.sycampaign .\proof\5.orders
.\bin\sy.exe campaign-export .\Puzzle\game.sycampaign .\bin\Game.exe .\Player
.\Player\Game.exe
```

The unedited puzzle should print `campaign=victory` on the third command. The template numbers are `0` RTS, `1` adventure, `2` settlement, `3` turn-based tactics, `4` mixed campaign, `5` puzzle and `6` blank. Matching command files for 0–5 are under [proof](proof). Amber Crossing uses [amber.orders](sdk/examples/amber.orders). Change the commands when you change a level's objectives or layout.

For a release build with automated checks, run [Build-Windows.ps1](Build-Windows.ps1) followed by [Package-Studio.ps1](Package-Studio.ps1). Packaging tests the exported games and generates the [offline gallery](gallery/index.html). Open the gallery locally after extraction.
