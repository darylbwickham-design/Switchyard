# Switchyard Studio

Build an isometric game for Windows. Paint a map, set up a cast or an army, connect chapters, design a title screen and export a standalone player. Studio and the player share a C++20 simulation.

**[Download Studio for Windows x64](https://github.com/darylbwickham-design/Switchyard/releases/latest/download/Switchyard-Studio-x64.zip)** · [Play the seven games](https://github.com/darylbwickham-design/Switchyard/releases/latest/download/Seven-Games-x64.zip) · [Make your first game](Game-Studio.md) · [Release notes](CHANGELOG.md)

![A selected vehicle in Port Sable follows the road around another unit, leaving a short trail as it moves](gallery/Port-Sable-travel.gif)

*Port Sable, Sunward Front. This loop shows the player rendering an actual move order at normal speed.*

## Start here

| I want to… | First step |
| --- | --- |
| Play | Extract **Seven-Games-x64.zip**. Open a game's folder and start `Game.exe`. Try **The Meridian Passage** to play four genres in one campaign. |
| Make a game | Extract **Switchyard-Studio-x64.zip** into a writable folder. Launch `bin\Switchyard.exe` and choose **Start blank** or **Create project**. |
| Change an example | Choose **Open game** and open `Games\Sunward Front\game.sycampaign` in the kit. Choose **Edit level**. **F5** runs the level, **Ctrl+S** saves it and **F2** returns to the game workspace. |
| Build from source | Use Visual Studio 2022 with Desktop development with C++ and the C++ CMake tools for Windows. Follow [Build and run](Run.md). |

![The five-chapter Meridian Passage campaign open in the game workspace](gallery/game-workspace.png)

## Choose a starting point

The kit includes seven editable games with 25 chapters. Six are built into Studio. The seventh, Amber Crossing, comes from the example C++ template plugin. You can also start with a blank map from 6 × 6 to 256 × 256 cells, including rectangular sizes.

| Real-time strategy | Party adventure |
| --- | --- |
| [![Sunward Front coastal base](gallery/Port-Sable.png)](Skirmish.md) | [![The Last Survey party exploring a settlement](gallery/party.png)](Story.md) |
| **Sunward Front** · Harvest ore, power a base, train units and command a fleet. | **The Last Survey** · Write dialogue and place relics, healing camps and gates. |
| **Settlement** | **Turn-based tactics** |
| [![River Charter town](gallery/settlement.png)](Game-Studio.md) | [![Cold Signal squad and action panel](gallery/tactics.png)](Game-Studio.md) |
| **River Charter** · Balance housing, food and parks. | **Cold Signal** · Spend action points on movement and fire. |
| **Puzzle** | **Mixed campaign** |
| [![Lighthouse puzzle in The Beacon Isles](gallery/lighthouse.png)](Story.md) | [![Chapter selection and title menu](gallery/title-screen.png)](Campaign.md) |
| **The Beacon Isles** · Use a conversation on one island to change the next. | **The Meridian Passage** and **Amber Crossing** · Switch genres between chapters. |

[Download all 22 screenshots and the offline gallery](https://github.com/darylbwickham-design/Switchyard/releases/latest/download/Hero-Shots.zip)

## Play the RTS

Select a unit or drag around a squad, then right-click the ground, an enemy or ore. The first valid move, attack, harvest, build or training order starts a solo match. Press **Space** to pause and plan. **F1** opens the match menu.

[Learn the controls and build a base](Skirmish.md) · [Design units and play a duel](Behaviors.md)

## Creator guides

| Task | Guide |
| --- | --- |
| Build and release a two-chapter game | [First project](Game-Studio.md) · [Campaigns and menus](Campaign.md) · [Publishing](Publishing.md) |
| Paint a setting and choose models | [Terrain and materials](Landscape.md) · [Model library](Arsenal.md) |
| Add a puzzle, dialogue or persistent choice | [Story rules](Story.md) |
| Design objectives, triggers or reinforcements | [Tactical mission editor](Mission-editor.md) · [Rule workbench](Rule-authoring.md) |
| Test an economy or a multiplayer match | [Strategy lab](Strategy.md) · [Multiplayer](Multiplayer.md) |
| Extend the tools and runtime | [C++ plugin SDK](sdk/README.md) · [Architecture](Architecture.md) · [Engine research](Engine-history.md) |

### What you can customize

The library includes 5,120 model variants across 80 base designs and 3,072 terrain tiles across 48 materials. RTS behavior settings combine into 24,192 configurations. The guides explain how the variations are built and which settings affect each unit.

This early release supports single-player campaigns, standalone two-player RTS duels and a separate cooperative tactical workflow. Scene rules use the built-in grid and interactions. New simulation systems require C++ work. Native plugins run with your account's permissions. Load DLLs only from sources you trust.

## Build and verify

Run these commands in PowerShell from the repository root.

```powershell
.\Build-Windows.ps1
.\build\windows-Release\Switchyard.exe
```

The build script compiles the editor, player, command-line tools, plugin examples and tests. Run `.\Package-Studio.ps1` to regenerate the gallery and test the exported games from freshly extracted archives. The [packaging guide](Publishing.md) explains how to read the verification report.
