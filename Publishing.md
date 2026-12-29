# Publish a game for Windows

[Make a game](Game-Studio.md) · [Campaigns](Campaign.md) · [Multiplayer](Multiplayer.md) · [Developer kit](Distribution.md)

Studio exports a local Windows x64 build. Keep the editable project for future work. Give players the complete exported folder or an archive of it.

## Pick an export

| I want to share | Use | What the player receives |
| --- | --- | --- |
| A campaign with a title screen and linked chapters | **F2 → Export game** | `Game.exe`, `campaign.sycampaign`, `Play.txt`, mission files, a shared menu if configured and declared gameplay DLLs |
| The current map by itself | **Export level** | `Game.exe`, `game.syd` and any menu, sprite or look files used by the level |
| A standalone map in a ZIP | `sy zip` | The standalone files in one archive |
| A cooperative tactics test | `sy playtest-kit` | A client and a matching headless server. See [Multiplayer](Multiplayer.md). |

For a two-player RTS duel, distribute the same standalone skirmish to both players. [RTS hosting and joining](Behaviors.md) explains the connection. The campaign player is single-player.

## Publish a complete game

1. Apply edits inside each level editor. On the canvas press **Ctrl+S**. Save the title menu and the campaign as well.
2. Open **Story and branches**. Run **Check files**. Resolve missing maps, menus, bindings or DLLs before exporting.
3. Choose **Play game**. Check the starting chapter, a victory and a retry. If the story has branches, exercise each route.
4. Choose **Export game** and pick a fresh output directory outside the editable project. Keep each release in a separate directory.
5. Copy the entire output to another location. Launch its `Game.exe` there. Finish a chapter, close the game and use **Continue** to test the checkpoint. A chapter checkpoint restarts the current chapter.
6. Compress the exported directory. Extract that archive in another folder and repeat the launch check. Ship the archive with a short list of changes and controls.

The player resolves packaged files relative to the export. Moving only the executable breaks those references. The developer kit's `bin\Game.exe` is a template for exports.

### A reproducible example

Open PowerShell at the root of the extracted kit. Use new names for `MyFront`, `FrontPlayer` and the ZIP.

```powershell
.\bin\sy.exe new-game 0 .\MyFront
.\bin\sy.exe campaign-check .\MyFront\game.sycampaign
.\bin\sy.exe game-test .\MyFront\game.sycampaign .\proof\0.orders
.\bin\sy.exe campaign-export .\MyFront\game.sycampaign .\bin\Game.exe .\FrontPlayer
Compress-Archive -LiteralPath .\FrontPlayer -DestinationPath .\FrontPlayer.zip
```

The stock input plays Sunward Front's four chapters. Look for `campaign=victory`. If you change the map or goals, update a copy of the [input file](proof/0.orders) to reflect the new orders.

To export one editable example on its own, run the following command from the same kit root.

```powershell
.\bin\sy.exe zip '.\examples\North Point\North Point.syd' .\bin\Game.exe .\NorthPoint.zip
```

### Plugins and editable copies

- **Editor commands** run in Studio. Keep those DLLs with your tools.
- **Forge templates** generate ordinary editable files. Players can run Amber Crossing without the Forge DLL.
- **Gameplay predicates** can run in an exported campaign. Declare trusted providers in the campaign designer. Use [Harbour Watch](Campaign.md#advanced-example-with-a-native-plugin) to test a relocated game with a runtime plugin.

Share an editable copy by copying the original project folder and all referenced assets. Include instructions for any dependencies. Check the distribution rights for the artwork, audio and code you include.

## Build a Studio release

This section is for maintainers. Use a clean source directory and the [Windows toolchain](Run.md#build-from-source).

```powershell
.\Build-Windows.ps1
.\Package-Studio.ps1
```

Packaging creates a fresh `build\Studio-Release\verify-…` directory. It runs CTest, installs Studio, generates seven projects and captures the gallery. Then it extracts the kit, exports the projects, extracts the games into a separate folder and compares the Studio and player traces.

| Output | Purpose |
| --- | --- |
| `Switchyard-Studio-x64.zip` | Studio, editable projects, source, guides, SDK and examples |
| `Seven-Games-x64.zip` | All seven standalone games |
| `Meridian-Passage-x64.zip` | One five-chapter mixed campaign |
| `Hero-Shots.zip` | 22 native screenshots at 1440 × 900 and an offline gallery |
| `Verification.txt` | Test summary, trace hashes and SHA-256 hashes of the archives |

The scripted checks cover 25 chapter wins and compare 21 built-in chapters individually through the editor's mission-test path and standalone player. They check deterministic results. A separate hands-on pass should check window resizing, mouse and keyboard controls, visual pacing, sound and the experience on a second PC.

Compare any downloaded archive with the hash in the release report.

```powershell
Get-FileHash .\Switchyard-Studio-x64.zip -Algorithm SHA256
```

### If a release fails

| Symptom | Check |
| --- | --- |
| A level looks different after export | Apply the change, save the canvas, and export from the correct campaign. Confirm the look and sprite files are present. |
| A game starts at the wrong chapter | Check the starting chapter and the title menu action. Choose **New game** during the test. |
| Export refuses the destination | Choose an unused folder with a writable parent. |
| A relocated game cannot find a rule provider | Check the campaign's declared DLLs and copy the whole release. Review the [SDK loading contract](sdk/README.md). |
| The packaging script stops | Check the console, `CTest.txt`, `Install.log` and the relevant pair of files in `Traces` in the latest verification directory. |
