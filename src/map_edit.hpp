#pragma once

#include "model.hpp"
#include <optional>

namespace sy {

struct MapResize {
    int width, height;
    Tile fill;
};

struct ResizeImpact {
    int added{}, cropped{};
    std::size_t placements_outside{}, waves_outside{}, regions_outside{};
    std::size_t markers_outside{};
};

constexpr bool valid_map_dimensions(int width, int height) {
    return width >= 1 && height >= 1 && width <= max_map_size && height <= max_map_size;
}

// The cell at (0, 0) stays fixed. All surviving terrain, units and wave entries keep their coordinates.
ResizeImpact inspect_map_resize(const Project& project, MapResize bounds);
bool resize_map(Project& project, MapResize bounds, std::string& error);
std::vector<Cell> mission_landmarks(const Project& project);

std::vector<Cell> map_line(Cell from, Cell to);
std::vector<Cell> map_rectangle(Cell from, Cell to);
std::vector<Cell> contiguous_terrain(const Project& project, Cell start);

// A row-major snapshot. Both corners are inclusive. Origin is the top-left
// cell in map coordinates, including after rotation or a horizontal flip.
struct TerrainStamp {
    int width{}, height{};
    std::vector<Terrain> cells;
    friend bool operator==(const TerrainStamp&, const TerrainStamp&) = default;
};

std::optional<TerrainStamp> copy_terrain_region(const Project&, Cell, Cell);
void rotate_terrain_stamp(TerrainStamp&); // 90 degrees clockwise in map coordinates
void mirror_terrain_stamp(TerrainStamp&); // reverse X
bool can_paste_terrain(const Project&, Cell origin, const TerrainStamp&, std::string& error);
bool paste_terrain(Project&, Cell origin, const TerrainStamp&, std::string& error);

} // namespace sy
