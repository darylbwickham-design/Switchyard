# Build and run Switchyard on Windows

[First game](Game-Studio.md) · [Build from source](#build-from-source) · [Standalone maps](#make-a-standalone-map) · [Multiplayer](Multiplayer.md) · [SDK](sdk/README.md)

## Pick your starting point

| You have | Start here |
|---|---|
| A published game | Extract the whole folder. Run its `Game.exe`. |
| The Windows x64 developer kit | Extract to a writable folder. Run `bin\Switchyard.exe` and follow [Create a game](Game-Studio.md). |
| The C++ source | Build Studio and the player together using the instructions below. |

The `Game.exe` beside Studio is the runtime that Studio copies into your exports. Launch the copy in a published game folder to play that game.

## Build from source

Use Windows x64. In Visual Studio Installer, select **Desktop development with C++**, including the x64 build tools, a Windows SDK and **C++ CMake tools for Windows**. The build uses C++20, CMake 3.25 or newer and Ninja.

Open PowerShell in the directory containing [Build-Windows.ps1](Build-Windows.ps1).

```powershell
.\Build-Windows.ps1
.\build\windows-Release\Switchyard.exe
```

The script locates the Visual Studio tools, configures the project, builds it and runs CTest. A successful default build leaves the editor, `Game.exe`, the `sy.exe` command-line tools and `SwitchyardServer.exe` in `build\windows-Release`.

Use `-Configuration Debug` or `-Configuration RelWithDebInfo` for a separate build directory. Use `-SkipTests` for a quick rebuild. Run the full suite before packaging.

### Check a release

Run these from the source root after a Release build.

```powershell
.\Smoke-Test.ps1
.\Package-Studio.ps1
```

- [Smoke-Test.ps1](Smoke-Test.ps1) changes a flood delay, checks the two expected ticks, verifies a packaged replay and builds local co-op and sector strategy examples. Look in the printed **Export proof** directory for the outputs.
- [Package-Studio.ps1](Package-Studio.ps1) builds the developer kit and bundled games. It extracts them, runs scripted playthroughs and compares Studio and player reports. The final output line gives the verification directory. Inspect `Verification.txt` and the ZIPs there.

Scripted tests cover simulation outcomes. Also launch the exported game and try its menu, camera, selection and controls with a mouse and keyboard.

## Open the right editor

Studio starts in the game workspace. Choose **Canvas** to edit a standalone map. Press **F2** to return to the workspace.

| What you want to make | Where to start |
|---|---|
| A game with a title, chapters and alternate endings | [Start a project](Game-Studio.md), then [connect chapters](Campaign.md). Use **Play game** to test the whole sequence. |
| A puzzle, adventure, town or turn-based encounter | Open a scene in **Edit level objects**. Try [a locked crossing](Story.md). |
| A real-time base-building battle | On the canvas choose **Project → New base-building RTS — Dust Meridian**. Press **F5**, then **F1** for the match menu. See [RTS controls](Skirmish.md) and [abilities, saves and duels](Behaviors.md). |
| An escort, evacuation or timed squad mission | Open a tactical map and choose **Project → Mission editor**. See [visual triggers and objectives](Mission-editor.md). |
| A sector-based economy experiment | Open **Project → Iron Basin strategy lab**. This [standalone prototype](Strategy.md) uses its own project format. |

## Make a standalone map

On the canvas choose **Project → New blank map**. Set each dimension independently from 1 to 256 cells. Use [terrain tools](Landscape.md) to paint, resize or copy a region. **Scene look and weather** sets the landscape and lighting. Use the terrain itself to shape the routes units can take.

To try the original tactical mode, start from a sample with a squad already placed. **Project → Mission settings and waves** changes the time limit, win condition and reinforcements.

| Tactical sample | Win condition |
|---|---|
| Copper Mesa | Eliminate the hostiles, including scheduled waves. |
| White Pass or Juniper Valley | Keep a mobile squad member alive until time runs out. |
| Brinehook or Signal Hill | Protect the evacuation train and charge it for departure. Manage the power feeds and flooding. |

Use **Unit workshop** to change tactical roles, **Sprite workbench** to replace artwork and **Menu designer** to edit the main, pause and debrief screens. Save the map and its presentation together.

1. Press **F5**. Select a unit and right-click a destination, enemy or repair target. Use **Session → Playtest diagnostics** to inspect timing and recent events.
2. Choose **Stop test** to return to the draft. Save, then choose **Export game** on the standalone canvas or **Project → Export Windows ZIP**.
3. Run the exported `Game.exe`. In a solo tactical session, use **Session** to save progress or export a replay. For co-op, follow [Host a tactical mission](Multiplayer.md).

## Use the command line

For the remaining examples, open PowerShell in the developer kit's `bin` directory or the source build's `build\windows-Release` directory. Pick unused names for new projects, archives and output folders.

```powershell
.\sy.exe templates
.\sy.exe template blank '.\Wide draft.syd' 192 96
.\sy.exe template juniper-valley '.\Juniper Valley.syd'
.\sy.exe validate '.\Juniper Valley.syd'
.\sy.exe zip '.\Juniper Valley.syd' .\Game.exe '.\Juniper Valley.zip'
```

The first template creates a blank draft. The second creates a playable 160 × 96 valley. Extract the valley ZIP and run `Game.exe`. To check packaged content without opening a window, run `Game.exe --check` from the exported folder and check for exit code 0.

For single maps, `export`, `zip` and `playtest-kit` include files beside the map with the same base name. Optional arguments override these files in order. Pass `-` in a slot to omit that file.

| Slot | File | Contains |
|---|---|---|
| 1 | `.symenu` | Menus |
| 2 | `.sysprites` | Sprite overrides |
| 3 | `.sylook` | Scene appearance |

### Bake a vehicle

```powershell
.\sy.exe voxel-sample .\Tidebug.syvox
.\sy.exe voxel-bake .\Tidebug.syvox scout .\Tidebug.sysprites 8
.\sy.exe sprite-check .\Tidebug.sysprites
.\sy.exe export '.\Juniper Valley.syd' .\Game.exe .\ValleyPlayer - .\Tidebug.sysprites
```

This creates an editable voxel model and bakes eight views around one pivot. The last command publishes the valley with the new scout artwork and omits the custom menu.

For more automated checks, run `sy.exe nav-benchmark` to measure unit traffic and arrivals, [test alternate objective rules](Rule-authoring.md) against one replay or [compare a campaign](Game-Studio.md#create-and-verify-a-sample-in-powershell) before and after export.
