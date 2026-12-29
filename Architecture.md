# Switchyard architecture

[Overview](README.md) · [Creator guide](Game-Studio.md) · [Engine history](Engine-history.md) · [Plugin SDK](sdk/README.md)

Switchyard is a C++20 toolkit for making isometric games on Windows. A **game** links chapters in a campaign. Each **chapter** loads a map and the simulation that runs it. This lets a campaign switch from base building to a party adventure while keeping its title menu, chapter links and story progress.

## Follow a game from Studio to the player

```text
Studio or sy.exe
    writes game.sycampaign
           + title.symenu
           + chapter files (.syd) and optional companion files
                |
                v
    validate files and resolve chapter links
                |
                v
    export to a fresh folder
           Game.exe
           campaign.sycampaign
           campaign.symenu      if supplied
           missions/            numbered chapter files and companions
           plugins/             declared gameplay DLLs, if any
```

1. [Game Studio](src/studio_win.cpp) uses the [game builder](src/game_book.cpp) to create a game and add levels. The [campaign manifest](src/campaign.hpp) holds the entry chapter, menu, plugins and up to 64 chapters. Each chapter has a stable ID, a briefing, a project path and separate win and loss links. An empty link ends the campaign.
2. The [project model](src/model.hpp) stores a rectangular grid up to 256 cells on each axis. A tile records ground type, elevation, a low-road flag and surface ID. [Project I/O](src/content.cpp) reads the versioned `.syd` file. Companion files with the same stem can supply a look (`.sylook`), sprite bank (`.sysprites`) or menu (`.symenu`).
3. [Campaign export](src/campaign.cpp) checks references, validates the files and rewrites paths for the destination. For example, the first listed level becomes `missions/1.syd`. Its chapter ID stays the same, so links still work. Packaged paths must resolve inside the game folder. Distribute the folder together.
4. [Campaign flow](src/campaign_flow.cpp) tracks progress and follows the selected outcome. In a [story scene](Story.md), variables `V0` through `V15` are local to the level. A win commits `V16` through `V31` to campaign memory. Retries start from the last committed values.

## Choose the right simulation

| Gameplay | Runtime | Where to change it |
| --- | --- | --- |
| Base building and skirmishes | `sy::rts::World` validates orders and advances at 20 ticks per simulation second. | [Orders and simulation](src/rts.cpp), [unit behaviors](src/rts_behaviors.cpp), [group orders](src/group_orders.cpp), [goals](src/scenario.cpp) |
| Party adventure, settlement, turn-based tactics and custom rules | `sy::realm::Session` handles interactions, movement, turns and scripted events. | [Scene types](src/realm.hpp), [actions and rules](src/realm.cpp), [scene editor and player](src/studio_win.cpp) |
| Tactical missions | `sy::Session` runs placements, waves, triggers and objectives against its own copy of the project. | [Simulation](src/sim.cpp), [mission document](src/mission_document.hpp), [campaign rules](src/campaign_rules.cpp) |

The tactical rule system can load `.syrules` and `.sybind` files and call native predicates. Scene events and RTS behaviors have their own data formats. The [Strategy Lab](Strategy.md) has a separate [regional economy model](src/strategy.cpp).

### Where movement and input meet

The Win32 hosts turn clicks into commands. Simulation code decides which cells an actor can enter. Drawing code decides where to show it between updates.

- The [RTS player](src/rts_player_win.cpp) uses [travel samples](src/rts_travel.hpp) from consecutive ticks to draw movement between positions. A second redraw in the same tick leaves the simulation unchanged.
- Scene actions can return a `TravelTrace`. The host animates the recorded steps from the pre-action state, including turns around obstacles. Headless tests can apply the same action without waiting for animation.
- [World view](src/view_win.cpp) projects terrain onto a 2:1 isometric grid. When changing projection or elevation, check both drawing and mouse picking with the [view tests](tests/view_tests.cpp).

### Persistence and multiplayer

Campaign progress records chapter outcomes and memory. A solo RTS [checkpoint](src/rts_checkpoint.hpp) recreates a battle by replaying orders and checking the resulting state. [Two-player RTS](src/duel.cpp) uses a host to validate commands, distributes tick batches and compares checksums. Tactical co-op has a separate server. See the [multiplayer guide](Multiplayer.md) for setup and supported modes.

## Build targets and interfaces

[The CMake project](CMakeLists.txt) defines the libraries and executables. Studio and the standalone player share [one entry point](src/main_win.cpp). The `SWITCHYARD_PLAYER` build definition selects the player.

| Target | Responsibility |
| --- | --- |
| `switchyard_core` | Simulation, content, saves, maps, campaign data and packaging |
| `switchyard_desktop` | Win32 editors, gameplay windows, rendering, audio and networking |
| `switchyard_rule_sdk` | Native rule hosting and tactical campaign playback |
| `Switchyard.exe` and `Game.exe` | Authoring and standalone play |
| [`sy.exe`](src/cli.cpp) | Command-line creation, validation, replay and export |
| [`syforge.exe`](src/forge.cpp) | Runs trusted generator plugins in a separate process and writes editable game files |
| `SwitchyardServer.exe` | Tactical co-op server |
| `switchyard_gpu` | Separate Direct3D 11 sprite compositor exercised by [graphics tests](tests/sprite_gpu_tests.cpp) |

The interactive desktop uses software rendering and Win32 GDI. The [Dear ImGui backend guide](https://github.com/ocornut/imgui/blob/master/docs/BACKENDS.md) was a design reference. [Windows audio](src/audio_win.cpp) uses XAudio2. See [Microsoft’s XAudio2 version guide](https://learn.microsoft.com/en-us/windows/win32/xaudio2/xaudio2-versions) for platform details.

For native extensions, start with the [SDK examples](sdk/README.md). The C interfaces cover [editor commands](sdk/switchyard/plugin.h), [offline game generation](sdk/switchyard/forge.h) and [runtime rule predicates](sdk/switchyard/rule_plugin.h). Generated games can run without the generator. Games that call native predicates need the corresponding gameplay DLLs. Load only trusted native plugins.

## Trace a sample through the build

Run this in PowerShell from the folder containing [Build-Windows.ps1](Build-Windows.ps1). Install the Visual Studio **Desktop development with C++** workload and **C++ CMake tools for Windows**. Use fresh names for both output folders.

```powershell
.\Build-Windows.ps1
$bin = '.\build\windows-Release'
& "$bin\sy.exe" new-game 5 .\Beacon
& "$bin\sy.exe" game-test .\Beacon\game.sycampaign .\proof\5.orders
& "$bin\sy.exe" campaign-export .\Beacon\game.sycampaign "$bin\Game.exe" .\BeaconPlayer
& ".\BeaconPlayer\Game.exe"
```

The build script runs CTest. Template `5` creates **The Beacon Isles**. Read its [recorded actions](proof/5.orders) alongside the generated manifest to see how a chapter finishes and the next begins. For release checks, [Package-Studio.ps1](Package-Studio.ps1) compares playthroughs in Studio and the relocated player.
