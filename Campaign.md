# Design and publish a campaign

[Studio guide](Game-Studio.md) · [Story rules](Story.md) · [Tactical missions](Mission-editor.md) · [Plugin SDK](sdk/README.md)

A campaign is a single-player game with a title, an entry point and up to 64 chapters. Each chapter references a saved map. The campaign file (`.sycampaign`) stores the briefing and the destinations for victory and defeat.

You can link different kinds of maps. **The Meridian Passage** begins with exploration, moves through town building and turn-based combat, then ends with two RTS chapters.

## Change an outcome

1. Create a fresh **Sunward Front** project. Choose **Story and branches** in the game workspace. The same designer opens from **Project → Campaign designer** on the canvas.
2. Select **The Ice Locks**. Its **After victory** field points to **Port Sable**. Its **After defeat** field sends the player back to **Glass Divide**.
3. Change **After defeat** to **The Ice Locks** to let the player retry the crossing directly. Update the briefing and select **Preview briefing**.
4. Select **Apply changes**, then **Check files**. Read the route summary for unreachable missions or loops. Choose **Save** to write the manifest.
5. Choose **Test mission** and try the changed branch. Return to the workspace and choose **Play game** to check the opening menu and complete route.

Choosing the current mission as a destination creates a retry. Choosing **End campaign** ends the game with that outcome. Give every intended route a way to finish.

## Add or reuse a level

| Task | What to do |
|---|---|
| Add a new chapter | In the workspace, select **+ Add level** and choose a genre or **Blank custom level**. If the previous last chapter ended on victory, Studio connects that victory to the new chapter. |
| Include a saved map | In the campaign designer, choose **Import .syd**. **Add current map** uses the last saved version of the canvas. |
| Link an import | Enable **Link new mission to selected victory** before importing. Studio preserves any existing link. |
| Reuse a map with different outcomes | Choose **Duplicate**. The copy gets a new mission ID and still points at the same map. Use **Map** to select an independent copy if the terrain or actors should differ. |
| Change the opening level | Choose **Start mission**. **Up** and **Down** only change list order. |
| Remove a chapter | Choose **Remove**. Incoming links to that chapter become **End campaign**. The map file remains on disk. |

**Save as** writes another manifest and adjusts references to the existing files. To create a completely independent project, copy the entire game directory and check that the new manifest points at the copied files. Give it a fresh campaign ID to keep its checkpoints separate.

Campaign and mission IDs accept 1–64 letters, digits, dots, underscores or hyphens. Each mission ID must be unique in its campaign. Keep published IDs stable so existing saves can identify the game and mission. Titles allow 128 UTF-8 bytes and briefings allow 4,096.

## Set the title screen

Use **Title menu** in the workspace or choose an existing `.symenu` file under **Shared menu**. A shared menu takes priority over a menu beside an individual map.

- Give the main page a reachable button with the **Single player** action. Label it **New game**, **Start campaign** or another phrase that fits the game.
- Add **Resume** for players with an active checkpoint. You can label the button **Continue**.
- Use `{game.title}` in a text field to follow changes to the campaign title.
- **Level backdrop** displays the opening map on the main menu. The editor stores this setting as background color `0C1D25`. Choosing a different color returns to a solid background.

Select **Save and close**, then use **Play game** to verify the actual title screen. In the campaign designer, **Start campaign** goes directly to the opening mission, and **Test mission** starts at the selected chapter.

## Choose how a chapter ends

| Level type | Where to define the outcome |
|---|---|
| Custom, adventure, settlement or turn-based scene | [Story rules](Story.md) and the mode's own goals |
| Real-time strategy | **Edit bases and units → Victory** and headquarters destruction |
| Tactical mission with visual triggers | [Mission editor](Mission-editor.md). Leave **Rules** and **Bindings** empty in the campaign designer. |
| Tactical map with an external rule program | **Edit rules** for the `.syrules` program and **Edit bindings** for its `.sybind` connections to entities, feeds and cells |

An external tactical program must contain a finish action. Set **Winning player ID** to the player whose victory should advance the success branch. Defeat and a draw take the loss branch. Include a timeout if players could otherwise get stuck. A visual mission and an external program cannot control the same map.

## Test checkpoint behavior

Studio previews leave the published game's progress alone. To test saving, run the exported `Game.exe`, finish a chapter, enter the next chapter and exit. Start the game again and choose **Continue**.

The player reopens the saved chapter from its beginning. Checkpoints live under `%LOCALAPPDATA%\Switchyard\Campaigns\<campaign-id>.syprogress`. Scene variables V16–31 carry forward on victory. V0–15, squads and the local economy reset on entry. Solo RTS has [separate mid-match quicksaves](Behaviors.md).

## Export and move the game

1. Save level edits, menu edits and the campaign. Run **Check files**.
2. In the workspace, choose **Export game**. Pick an unused folder.
3. Copy that folder to another location. Run **Game.exe** there. Check the main menu, at least one victory route and a failure or retry.
4. Compress the whole folder for distribution. Ask players to extract it before launching.

The exporter writes `campaign.sycampaign`, the player, `Play.txt`, and a `missions` folder of numbered maps. It also copies any associated `.sylook`, `.sysprites`, `.symenu`, rule and binding files. The shared menu and any declared gameplay DLLs ship with the release. References are rewritten to work inside the new folder.

## Advanced example with a native plugin

**Harbour Watch** is a separate example generated from the developer kit. In **Brinehook Dispatch**, a native interval rule controls the gate and transmission clock. Power the gantry for 30 seconds. Failure opens an alternate path through **Emergency Crossing**.

```mermaid
flowchart LR
    Dispatch[Brinehook Dispatch] -->|Win| Ridge[Signal Hill]
    Dispatch -->|Loss| Emergency[Emergency Crossing]
    Ridge -->|Win| Victory[Campaign victory]
    Ridge -->|Loss| Emergency
    Emergency -->|Win| Victory
    Emergency -->|Loss| Defeat[Campaign defeat]
```

Run these PowerShell commands from a writable copy of the extracted developer kit. Choose unused names for both output folders.

```powershell
.\bin\sy.exe campaign-sample .\HarbourSource .\sdk\bin\interval_rule.dll
$campaign = '.\HarbourSource\Harbour Watch.sycampaign'
.\bin\sy.exe campaign-check $campaign
.\bin\sy.exe campaign-export $campaign .\bin\Game.exe .\HarbourRelease
```

Use **Open game** on the source manifest to inspect the branches and bindings. The release supports `--campaign-smoke` for a reference run and `--campaign-smoke-loss` to withhold the first power order and exercise the recovery branch.

```powershell
$player = '.\HarbourRelease\Game.exe'
Start-Process -FilePath $player -ArgumentList '--campaign-smoke win.txt' -Wait -WindowStyle Hidden
Start-Process -FilePath $player -ArgumentList '--campaign-smoke-loss recovery.txt' -Wait -WindowStyle Hidden
Get-Content .\win.txt, .\recovery.txt
```

**Only load DLLs you trust.** The campaign designer accepts up to 16 native rule providers through **Add trusted DLL**. Opening the manifest and checking files do not execute them. A playtest or exported game can execute them when entering a mission with an external program. A plugin error leaves the current checkpoint intact and reports the problem.

See [rule authoring](Rule-authoring.md) for bindings and [the SDK](sdk/README.md) for native predicates and Forge templates.
