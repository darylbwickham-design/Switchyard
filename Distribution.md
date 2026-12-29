# Switchyard Studio for Windows x64

Extract the complete kit into a writable folder. Start **`bin\Switchyard.exe`**. No compiler is needed to make a game with the included tools.

[Make a two-chapter game](Game-Studio.md) · [Edit an RTS](Skirmish.md) · [Publish a game](Publishing.md) · [View the offline gallery](gallery/index.html)

![The game workspace with a campaign open](gallery/game-workspace.png)

## Take a tour

1. Choose **Open game**. Navigate to **`Games\The Meridian Passage\game.sycampaign`**.
2. Choose **Play game** to start at the title menu. This campaign passes through an adventure, a town, turn-based tactics and two real-time battles.
3. Select a chapter and choose **Edit level**. Press **F5** to test the level. **Ctrl+S** saves changes to the level. **F2** returns to the game workspace.
4. To experiment on a fresh copy, choose a starter and **Create project**. Choose **Start blank** for your own map dimensions.
5. Choose **Export game** to create a standalone Windows folder. Share the whole output with players.

For a real-time battle, open **Sunward Front** and select **Port Sable**. Drag to select a squad. Right-click a destination or use **Move** and click a tile. **Space** pauses and **F1** opens the match menu.

## Find your tools

| Location | What's inside |
| --- | --- |
| `Games` | Seven editable projects, each with its own `game.sycampaign` |
| `bin\Game.exe` | Runtime template copied into your game's export |
| `bin\sy.exe` | Project checks, command replays and export commands |
| `bin\syforge.exe` | Tool for generating projects from trusted C++ templates |
| `bin\SwitchyardServer.exe` | Headless host for cooperative tactics |
| `sdk` | [Headers, examples and API reference](sdk/README.md). Sample DLLs are in `sdk\bin`. |
| `examples` and `proof` | Additional standalone RTS maps and scripted playthroughs |
| `src` and `tests` | C++ source and automated tests. See [Build and run](Run.md). |

## Guides

- [Terrain](Landscape.md), [models](Arsenal.md) and [RTS behaviors](Behaviors.md)
- [Story rules](Story.md), [campaigns](Campaign.md), [tactical missions](Mission-editor.md) and [rule programs](Rule-authoring.md)
- [Strategy lab](Strategy.md) and [multiplayer](Multiplayer.md)
- [Architecture](Architecture.md), [engine history](Engine-history.md) and [release notes](CHANGELOG.md)

Native plugins execute with your account's permissions. Only load DLLs you trust. Preserve the editable source projects separately from game exports.
