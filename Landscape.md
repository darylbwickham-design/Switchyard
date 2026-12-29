# Paint terrain and reuse map sections

[Studio guide](Game-Studio.md) · [Model library](Arsenal.md) · [Story rules](Story.md)

A cell has a terrain class, a height, a flood setting and an optional surface. The class determines movement rules. The surface controls appearance. Painting a water surface changes the class to water, so a shallow turquoise channel can still block a walking character.

## Paint a river with a crossing

1. Open **Edit level → Terrain library**. Choose **Water → River** or type `2817`.
2. Click a thumbnail and inspect its enlarged tile and repeated patch. Choose **Use surface**. The canvas automatically selects the matching brush.
3. Choose **Freehand** and drag a winding river across the map. Leave one cell dry where the road will cross.
4. Reopen the library. Pick **Road → Limestone causeway** (`1665`) and paint the crossing. Extend the road onto both banks.
5. Save and press **F5**. Ask a ground unit or character to cross. Check that it can reach both ends of the road.

![Terrain browser showing material families, variants, the current tile and a repeated patch](gallery/terrain-library.png)

Water cannot cover a placed object, waypoint, ore deposit or other protected cell. Move the object or choose a different route. If a ship starts on a tile, relocate it before replacing that water with land.

**Automatic** uses the scene palette. A grass tile might show sagebrush in the desert or a pine in snow country. To repaint with automatic materials, choose **Automatic**, apply it, then select the intended terrain brush. An explicit surface keeps its material colors and responds to scene lighting, tint, precipitation and atmospheric effects.

## Copy and transform a stamp

Use a stamp to repeat a bridge approach, street corner or patch of woodland.

1. Choose **Select terrain region** and drag a rectangle.
2. Press **Ctrl+C** or choose **Copy region**. Switch to **Paste terrain stamp** if needed.
3. Press **R** to rotate by 90 degrees or **M** to mirror. Click to place, then press **Esc** to leave the tool.

The stamp copies terrain cells. Placed objects, units and story rules stay where they are. Use **Project → Resize map** to expand the canvas or trim unused space. Move any referenced objects, starts, waypoints and rule locations inside the new bounds before shrinking.

## Three starting palettes

| Landscape | Ground | Detail and routes |
|---|---|---|
| Desert pass | Sunbaked ochre with a crescent of dune sand | Raise rust shale by one to three steps. Trace a convoy trail between ridges and dot the slopes with sagebrush. |
| Alpine crossing | Fresh snow broken up with wind drift | Group snow pines away from the route. A polar track beside a glacial lake gets a steel parapet. |
| River valley | Pasture and a winding river | Add reeds to the banks and woodland behind them. Leave clear sightlines to buildings. |

Decorative trees, stones and parapets do not occupy simulation cells. To block a route in a scene, place a **Scenery** object in **Edit level objects**.

## Surface ID reference

The 48 materials each have 64 variants, for 3,072 surfaces. The table gives the first ID of each material. Add 0–63 to select a variant. For example, the river series runs from 2817 through 2880. ID `0` selects Automatic.

| Class | First ID | Material | Class | First ID | Material |
|---|---:|---|---|---:|---|
| Dirt | 1 | Sunbaked ochre | Road | 1537 | Tar road |
| Dirt | 65 | Dune sand | Road | 1601 | Convoy trail |
| Dirt | 129 | Iron wash | Road | 1665 | Limestone causeway |
| Dirt | 193 | Gravel bar | Road | 1729 | Brick street |
| Dirt | 257 | Forest loam | Road | 1793 | Slag road |
| Dirt | 321 | Rust shale | Road | 1857 | Polar track |
| Dirt | 385 | Basalt | Rail | 1921 | Cinder line |
| Dirt | 449 | Marsh silt | Rail | 1985 | Timber line |
| Dirt | 513 | Salt crust | Rail | 2049 | Pale ballast |
| Dirt | 577 | Fresh snow | Rail | 2113 | Freight siding |
| Dirt | 641 | Wind drift | Concrete | 2177 | Concrete yard |
| Dirt | 705 | Glacial moraine | Concrete | 2241 | Limestone terrace |
| Grass | 769 | Wildflower meadow | Concrete | 2305 | Slate court |
| Grass | 833 | Pasture | Concrete | 2369 | Naval deck |
| Grass | 897 | Woodland floor | Concrete | 2433 | Steel plates |
| Grass | 961 | Sagebrush | Concrete | 2497 | Bronze panels |
| Grass | 1025 | Riverside reeds | Concrete | 2561 | Setts |
| Grass | 1089 | Moss carpet | Concrete | 2625 | Arctic apron |
| Grass | 1153 | Snow pines | Water | 2689 | Deep ocean |
| Grass | 1217 | Purple heath | Water | 2753 | Reed creek |
| Grass | 1281 | Fern thicket | Water | 2817 | River |
| Grass | 1345 | Golden steppe | Water | 2881 | Turquoise shallows |
| Grass | 1409 | Stubble field | Water | 2945 | Glacial lake |
| Grass | 1473 | Tundra | Water | 3009 | Brine pool |

## How tiling works

[The terrain renderer](src/landscape.cpp) generates textures in C++. Variants of the same material share matching edges and differ in their interiors. Different materials have visible transitions. Foliage and painted lines can extend across cell boundaries.

Nearby cells influence boundary color. Higher neighbors cast contact shadows. Exposed elevation changes show rock or masonry. The renderer caches static ground and draws units, weather, selection outlines and water highlights over it. Changes to the terrain, camera, scene look, viewport, projection or flood state rebuild the cache. At overview scale, simpler details keep roads and coastlines legible.

[The landscape tests](tests/landscape_tests.cpp) sample each variant, compare opposing edges of consecutive variants within each family and check repainting, flooding, clipping and repeatability.
