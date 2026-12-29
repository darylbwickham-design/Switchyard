# Switchyard Studio 0.1.0

First public Windows x64 preview of the isometric game editor and player.

## Choose a download

- **Switchyard-Studio-x64.zip** includes Studio, seven editable projects, guides, the plugin SDK and C++ source. Extract it and run `bin\Switchyard.exe`.
- **Seven-Games-x64.zip** contains seven standalone games with 25 chapters. Start `Game.exe` inside any game folder.
- **Meridian-Passage-x64.zip** is a smaller download with one five-chapter campaign. Extract it and run `Game.exe`.
- **Hero-Shots.zip** contains the 22-image gallery. Open `index.html` locally.
- **Verification.txt** lists scripted playthrough results and SHA-256 hashes.

## What's included

- Author branching campaigns, title menus, briefings, objectives and checkpoints. Mix real-time strategy, party adventure, settlement, turn-based tactics and custom scenes.
- Paint rectangular maps up to 256 × 256 cells. Browse the modular model library and terrain materials, then test a chapter from the editor.
- Watch units travel across terrain. Use the squad portraits, command buttons, minimap and production queue. Press **F1** in an RTS match for controls.
- Preview routes and action costs in scene play. Click during travel to queue the next destination.
- Extend Studio with editor commands and project templates. Ship trusted native predicates with campaign missions.

## Scope of this preview

Campaigns are single-player. Two-player RTS duels and cooperative tactical play use separate standalone workflows on a trusted network. The plugin interfaces cover specific operations. Adding a new simulation model requires C++ code.

The release checks compare scripted results in Studio and relocated exports. Offscreen tests exercise rendering, travel and control hit areas. Physical input, audio playback and a second PC still need hands-on testing.
