# Play and test multiplayer

[RTS duels](#start-an-rts-duel) · [Tactical co-op](#host-a-tactical-mission) · [Dedicated server](#package-a-co-op-test) · [Verification](#verify-a-network-run)

Open the **same standalone map** in two copies of Studio or use matching exports. Campaigns and scene levels are single-player. A chapter with an RTS map can be exported as a standalone level for a duel.

| Mode | Players | Connection | Start |
|---|---|---|---|
| RTS duel | Two opposing commanders | Same PC or private LAN, TCP 24868 | Automatic once connected |
| Tactical co-op | Host and one or two guests | Desktop controls use this PC, TCP 24970 | All guests ready, then host starts |
| Tactical server | Server in the host slot and one or two guests | Local by default, configurable for development clients | Server starts when the requested count is present and everyone is ready |

Use trusted peers only. Both modes use plain TCP without authentication or encryption. The clients simulate the full world, including units hidden by fog. There is no public matchmaking or reconnect.

## Start an RTS duel

1. Open the standalone battlefield in both editors. To try a built-in one, choose **Canvas → Project → New base-building RTS — Dust Meridian** in each copy.
2. In the first copy choose **Project → Host duel**. In the other choose **Project → Join duel**.
3. Enter `127.0.0.1` on both sides for a local match. On a trusted LAN, both players enter the host computer's private IPv4 address.
4. The host plays the first faction, the guest the second. Destroy the opposing headquarters. A duel disables the computer commander and solo objectives for that match.

Press **F1** to review controls, change sound or leave. The match continues while the menu is open. Saves, pause, speed changes and local restart are disabled. See [RTS behavior and duels](Behaviors.md) for combat, ownership and order timing.

**In an export**, a default RTS launch goes straight into solo play. For a local duel, run one command in each of two PowerShell windows opened in the exported game directory.

```powershell
.\Game.exe --host-local
```

```powershell
.\Game.exe --join-local
```

To offer duels from a custom title menu, make **Host game** and **Join game** reachable from the opening screen. Keep **Single player** available too. The multiplayer menu actions open the address prompt.

## Host a tactical mission

The original squad missions support cooperative play. Use **Project → New from Signal Hill** on the canvas or open your own tactical map. Include a walker, crawler or scout for each participant.

1. In Studio choose **Project → Host local playtest**. In a second copy choose **Project → Join local playtest**. In an exported tactical game, use **Multiplayer → Host game** and **Multiplayer → Join game** on the default menu.
2. Each guest selects **Multiplayer room → Ready up**. The host selects **Multiplayer room → Start match**.
3. Read the unit IDs in the role display. Select a friendly unit and right-click to move, attack or repair when the unit supports that order. Drag selection picks only units you control.

The game sorts the starting mobile allies by ID. The host owns the first unit and any unassigned units. The first guest gets the second unit and the second guest gets the third. Losing a unit leaves the other assignments intact. On evacuation maps the host also controls power.

For repeated tests, use the local startup switches shown above. `--solo` bypasses the menu for solo play. Studio accepts a project path before the switch, for example `Switchyard.exe Signal.syd --host-local`.

## Package a co-op test

From a tactical map choose **Project → Export client and server kit**. A custom menu must have a reachable **Join game** action. The exporter requires at least two friendly mobile units.

To build the same kit in PowerShell, start in the developer kit's `bin` directory or a [source build's](Run.md) `build\windows-Release` directory. Choose a new destination folder.

```powershell
.\sy.exe signal-hill .\Signal.syd
.\sy.exe playtest-kit .\Signal.syd .\Game.exe .\SwitchyardServer.exe .\Coop
```

The output contains `client`, `server`, `README.txt` and `playtest.json`. The README includes the menu route for this project. The client gets the presentation files. Both folders get an identical `game.syd`. Editor plugins stay out of the kit.

Start the host from the same PowerShell window.

```powershell
.\Coop\server\SwitchyardServer.exe .\Coop\server\game.syd --players 2 --auto-host
```

Within **60 seconds**, open `Coop\client\Game.exe`, choose **Multiplayer → Join game** and then **Multiplayer room → Ready up**. The server occupies one slot, so one guest completes this test. Press **Ctrl+C** in the server console to stop. Restart the server for the next run.

### Server options

| Option | Behavior |
|---|---|
| `--players 2` or `--players 3` | Minimum participants including the host. Use 3 for two guests and provide at least three mobile allies. |
| `--auto-host` | In an evacuation, set power and assign a train guard. Other scenarios keep the host units at their starting positions with automatic fire. |
| `--port N` | Default 24970. Use 0 to choose a free port and read the assigned port from the server log. |
| `--bind private-ip` | Bind an explicit private IPv4 address for a trusted LAN test. Defaults to `127.0.0.1`. |
| `--timeout N` | Limit the entire run to N seconds. The lobby still has its own 60-second timeout. |
| `--fast` | Accelerate automated tests. |

The server command line controls the bind address and port. Editing `playtest.json` alone has no effect. For a nondefault address or port, a source build includes `SwitchyardTestClient.exe`. Supply `--host` and `--port` to that client. The desktop tactical join button always uses local defaults.

## Verify a network run

At connection, peers compare protocol and initial game identity. A guest sends requests. The host checks ownership and legality, commits accepted orders and advances one tick. Each guest replays those orders and compares the completed tick and checksum. A mismatch or disconnect ends the session.

The queue holds 32 requests per player. The host processes up to eight per player per tick. A preview can still fail if an earlier order consumes a resource or occupies a destination. For repeatable testing, compare peers within one run or retain the accepted orders with their actual tick numbers. Network arrival times can change across runs.

The [Windows build](Run.md) runs these tests through CTest.

| Test | What it checks |
|---|---|
| RTS duel | Two TCP peers, formations, ownership, map mismatch and divergence |
| Tactical multiplayer | 120 ticks across processes, rejected unauthorized orders, mismatched projects and disconnects |
| Dedicated match | Packaged server and development client agree through Signal Hill's 3,600 ticks |
| Deployment | Matching missions, client menus and sprites, repeatable contents and refusal to overwrite an existing kit |

A server exit code of 0 means the match completed. Check the final `outcome` in the server log to see who won. For an automated guest that should fail a test on defeat, use `SwitchyardTestClient.exe` with `--expect-win`.
