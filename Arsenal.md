# Choose models and RTS loadouts

[Studio guide](Game-Studio.md) · [Unit behavior](Behaviors.md) · [Terrain library](Landscape.md)

The model library offers 5,120 modular variants across ten families. A **model** determines what an object looks like. Its **role** and, for RTS units, its **behavior** determine what it can do.

## Replace a scene object

1. Open a custom, adventure, settlement or turn-based level. Choose **Edit level objects**.
2. Click a placed object or select its type from the list. To change a single object independently, use **+ Type** to create a separate type, then replace that placement.
3. Click **Choose model**. Pick a family and click a thumbnail. To try the models from *The Beacon Isles*, type `3070` for the cartographer, `3071` for the keeper or `4605` for the lighthouse.
4. Choose **Use model**, then **Apply** in the object editor. Save the map with **Ctrl+S**.

The preview fits each model into the available space. Check its actual size beside neighboring objects on the map.

## Give a fighter a new role in battle

Open an RTS level and choose **Edit bases and units**. Select a fighter type and choose **Model + AI**.

![The loadout browser shows walker designs on the left and the selected unit's weapon, support, priority, stance and travel options on the right](gallery/model-library.png)

1. Pick an aircraft model. Select the **Travel** value and choose **Air** to let it fly. A fighter with **Ground** travel still needs a land route even if it looks like an aircraft.
2. Set **Weapon**, **Support**, **Priority** and **Stance**. Click a value to open its list, or use the arrows to cycle through choices. The description explains the selected effect.
3. Choose **Apply loadout**, then **Apply RTS**. Save and press **F5** to test movement and combat.

For ships, use **Naval** travel and place them on water. Buildings use **Hold** and **Ground**. If a control is disabled, click its row for the requirement. Armed units need damage, range and cooldown for combat effects.

**Automatic** chooses the default model for the RTS role. A fighter's travel mode and movement speed can affect that choice. **Reset** restores default behavior. These controls change different settings.

## Browser controls

A page shows 32 IDs. In a model family the eight columns change the base design. Each row changes the kit. Two consecutive pages cover all eight kits for one equipment package. **Show selected** returns to the current model in the scene picker.

| Key | Action |
|---|---|
| Digits | Jump to an ID. Use `0` for Automatic in the RTS loadout or terrain browser. |
| Arrow keys | Move through the grid. |
| Page Up, Page Down or wheel | Browse pages while keeping the selection. |
| Home or End | Select the first or last numbered asset. |
| Q or E | Rotate the model preview by 45 degrees. |
| T | Switch preview team colors. |
| Tab, then − or + | Select a behavior setting, then cycle its value. |
| Enter or Esc | Apply the choice or discard the draft. |

Preview rotation and team colors do not alter the saved placement. Use **Rotate** in the object editor to set the facing of a new placement.

## Model ID reference

Each family has 512 slots, combining eight base designs, eight kits and eight equipment packages. The table lists the standard base designs. Three slots have dedicated character or lighthouse meshes, listed above. Facing, team color and animation phase do not add to the count.

| IDs | Family | Bases in column order |
|---|---|---|
| 1–512 | Armor | Kestrel, Hornbill, Ridgecat, Helix, Peregrine, Bison, Rockslide, Redoubt |
| 513–1024 | Utility | Dredger, Overland, Iron mule, Prospector, Salt ox, Granite, Landtrain, Tundra |
| 1025–1536 | Walkers | Heron, Jerboa, Ibex, Glasswing, Mastiff, Scarab, Mantle, Crag spider |
| 1537–2048 | Aircraft | Swift, Cormorant, Seabat, Stingray, Kitewing, Hammer fin, Osprey, Broadtail |
| 2049–2560 | Naval | Skiff, Clipper, Foil, Picket boat, Corvette, Twin hull, Monitor, Fleet tender |
| 2561–3072 | Infantry | Surveyor, Ranger, Sapper, Sentinel, Miner, Warden, Pathfinder, Heavy guard |
| 3073–3584 | Structures | Command post, Power station, Ore mill, Assembly bay, Turret, Barracks, Signal array, Launch silo |
| 3585–4096 | Props | Container yard, Storage tank, Relay mast, Crystal seam, Barricade, Floodlights, Loading crane, Vent stack |
| 4097–4608 | Village | Cottage, Townhouse, Forge, Windmill, Watchtower, Shop, Chapel, Barn |
| 4609–5120 | Adventure | Oak, Pine, Palm, Ruins, Chest, Obelisk, Camp, Well |

For procedural variants, use zero-based indices in this formula.

```text
id = 1 + family × 512 + base + kit × 8 + package × 64
```

The kits in index order are Arc, Dune, Harbor, Vale, Rook, Frost, Flint and Solar. The interface labels packages 1–8. Kits and packages change geometry such as suspension, roof equipment, rigging, cargo and foliage.

## Rendering and verification

[The C++ renderer](src/arsenal.cpp) assembles meshes and rasterizes sprites on demand. A world cell spans 32 model units and projects to a 64 × 32 diamond at standard scale. Eight headings start at east and turn clockwise. Walkers, aircraft and infantry each have four motion phases.

Camera and sun depth buffers handle occlusion and self-shadowing. Each sprite includes a shadow for flat ground. The shadow does not follow uneven terrain or project onto nearby structures. A per-thread cache holds up to 384 sprites or 48 MiB, evicting the least recently used entries. Cached draws use a GDI alpha blend. Changes to mesh generation require a rebuild.

[The model test](tests/arsenal_tests.cpp) compares all 5,120 rendered images and their alpha masks at a fixed scale, team, heading and phase. The masks include cast shadows. It also checks representative rotations, team colors, animation, scaling, defaults, invalid IDs and cache eviction.

To generate a labeled sheet of the 80 base designs, run this command from a Release build directory.

```powershell
.\arsenal_tests.exe .\samples.bmp
```
