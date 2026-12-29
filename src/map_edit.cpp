#include "map_edit.hpp"
#include "rts_behaviors.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace sy {
namespace {
bool valid_grid(int width, int height, std::size_t cells) {
    return valid_map_dimensions(width, height) && cells == static_cast<std::size_t>(width * height);
}
} // namespace

std::vector<Cell> mission_landmarks(const Project& project) {
    std::vector<Cell> cells;
    if (project.mission) {
        for (const auto& route : project.mission->routes)
            cells.insert(cells.end(), route.points.begin(), route.points.end());
    }
    if (project.scene) {
        for (const auto& p : project.scene->pieces) cells.push_back(p.cell);
        for (const auto& rule : project.scene->rules) {
            if (rule.cell!=Cell{-1,-1}) cells.push_back(rule.cell);
            if (rule.action==realm::remove_at) cells.push_back(rule.target);
        }
    }
    if (project.skirmish) {
        auto& g=project.skirmish->goal;
        if (g.kind==1 || g.kind==3) cells.push_back(g.center);
        for (const auto& start : project.skirmish->starts) cells.push_back(start.cell);
        for (const auto& ore : project.skirmish->deposits) cells.push_back(ore.cell);
    }
    return cells;
}

ResizeImpact inspect_map_resize(const Project& project, MapResize bounds) {
    if (!valid_map_dimensions(bounds.width, bounds.height)) return {};
    const int shared = std::min(project.width, bounds.width) * std::min(project.height, bounds.height);
    const auto outside = [bounds](Cell cell) { return cell.x >= bounds.width || cell.y >= bounds.height; };
    const auto regions = project.mission ? std::ranges::count_if(project.mission->regions, [&](const MissionRegion& region) {
        return outside(region.from) || outside(region.to);
    }) : 0;
    return {bounds.width * bounds.height - shared, project.width * project.height - shared,
            static_cast<std::size_t>(std::ranges::count_if(project.placements, outside, &Placement::cell)),
            static_cast<std::size_t>(std::ranges::count_if(project.waves, outside, &Wave::entry)),
            static_cast<std::size_t>(regions),
            static_cast<std::size_t>(std::ranges::count_if(mission_landmarks(project), outside))};
}

bool resize_map(Project& project, MapResize bounds, std::string& error) {
    error.clear();
    if (!valid_map_dimensions(bounds.width, bounds.height)) {
        error = "Enter a width and height from 1 to " + std::to_string(max_map_size) + " cells.";
        return false;
    }
    const auto impact = inspect_map_resize(project, bounds);
    if (impact.placements_outside || impact.waves_outside) {
        error = "Move the units and wave entries outside the proposed bounds before resizing.";
        return false;
    }
    if (impact.regions_outside) {
        error = "Adjust mission regions outside the proposed bounds before resizing.";
        return false;
    }
    if (impact.markers_outside) {
        error = "Move level objects, rules, waypoints, skirmish starts and deposits inside the new map bounds first.";
        return false;
    }
    if (bounds.width == project.width && bounds.height == project.height) return true;
    std::vector<Terrain> terrain(static_cast<std::size_t>(bounds.width * bounds.height), Terrain{bounds.fill});
    const int columns = std::min(project.width, bounds.width);
    for (int y = 0; y < std::min(project.height, bounds.height); ++y)
        std::copy_n(project.terrain.begin() + y * project.width, columns, terrain.begin() + y * bounds.width);
    project.width = bounds.width;
    project.height = bounds.height;
    project.terrain = std::move(terrain);
    return true;
}

std::vector<Cell> map_line(Cell from, Cell to) {
    const int dx = std::abs(to.x - from.x);
    const int dy = -std::abs(to.y - from.y);
    const int sx = from.x < to.x ? 1 : -1;
    const int sy = from.y < to.y ? 1 : -1;
    int error = dx + dy;
    std::vector<Cell> cells;
    cells.reserve(static_cast<std::size_t>(std::max(dx, -dy) + 1));
    cells.push_back(from);
    while (from != to) {
        const int twice = 2 * error;
        if (twice >= dy) { error += dy; from.x += sx; }
        if (twice <= dx) { error += dx; from.y += sy; }
        cells.push_back(from);
    }
    return cells;
}

std::vector<Cell> map_rectangle(Cell from, Cell to) {
    const auto [left, right] = std::minmax(from.x, to.x);
    const auto [top, bottom] = std::minmax(from.y, to.y);
    std::vector<Cell> cells;
    cells.reserve(static_cast<std::size_t>((right - left + 1) * (bottom - top + 1)));
    for (int y = top; y <= bottom; ++y)
        for (int x = left; x <= right; ++x) cells.push_back({x, y});
    return cells;
}

std::vector<Cell> contiguous_terrain(const Project& project, Cell start) {
    if (!project.contains(start)) return {};
    const auto terrain = project.terrain[project.index(start)];
    std::vector<bool> visited(project.terrain.size());
    std::vector<Cell> cells{start};
    visited[project.index(start)] = true;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        const auto cell = cells[i];
        for (const auto delta : {Cell{1, 0}, Cell{0, 1}, Cell{-1, 0}, Cell{0, -1}}) {
            const Cell adjacent{cell.x + delta.x, cell.y + delta.y};
            if (!project.contains(adjacent)) continue;
            const auto index = project.index(adjacent);
            if (visited[index] || project.terrain[index] != terrain) continue;
            visited[index] = true;
            cells.push_back(adjacent);
        }
    }
    return cells;
}

std::optional<TerrainStamp> copy_terrain_region(const Project& project, Cell from, Cell to) {
    if (!valid_grid(project.width, project.height, project.terrain.size()) ||
        !project.contains(from) || !project.contains(to)) return std::nullopt;
    const auto [left, right] = std::minmax(from.x, to.x);
    const auto [top, bottom] = std::minmax(from.y, to.y);
    TerrainStamp stamp{right - left + 1, bottom - top + 1, {}};
    stamp.cells.reserve(static_cast<std::size_t>(stamp.width * stamp.height));
    for (int y = top; y <= bottom; ++y) {
        auto first = project.terrain.begin() + project.index({left, y});
        stamp.cells.insert(stamp.cells.end(), first, first + stamp.width);
    }
    return stamp;
}

void rotate_terrain_stamp(TerrainStamp& stamp) {
    if (!valid_grid(stamp.width, stamp.height, stamp.cells.size())) return;
    std::vector<Terrain> rotated(stamp.cells.size());
    for (int y = 0; y < stamp.height; ++y)
        for (int x = 0; x < stamp.width; ++x)
            rotated[x * stamp.height + stamp.height - y - 1] = stamp.cells[y * stamp.width + x];
    stamp.cells.swap(rotated);
    std::swap(stamp.width, stamp.height);
}

void mirror_terrain_stamp(TerrainStamp& stamp) {
    if (!valid_grid(stamp.width, stamp.height, stamp.cells.size())) return;
    for (auto it = stamp.cells.begin(); it != stamp.cells.end(); it += stamp.width)
        std::reverse(it, it + stamp.width);
}

bool can_paste_terrain(const Project& project, Cell origin, const TerrainStamp& stamp, std::string& error) {
    error.clear();
    if (!valid_grid(stamp.width, stamp.height, stamp.cells.size())) {
        error = "Copy a complete rectangle of terrain first.";
        return false;
    }
    if (!valid_grid(project.width, project.height, project.terrain.size()) ||
        !project.contains(origin) || stamp.width > project.width - origin.x ||
        stamp.height > project.height - origin.y) {
        error = "Move the stamp so its entire rectangle fits inside the map.";
        return false;
    }
    for (const auto& t : stamp.cells) {
        if (t.tile > Tile::grass || t.elevation > 7) {
            error = "The stamp contains an unknown tile or an elevation outside 0 to 7.";
            return false;
        }
    }
    const auto submerged = [&](Cell c) {
        if (!project.contains(c)) return false;
        const int x = c.x - origin.x, y = c.y - origin.y;
        return x >= 0 && y >= 0 && x < stamp.width && y < stamp.height &&
               stamp.cells[y * stamp.width + x].tile == Tile::water;
    };
    if (project.skirmish) for (auto& a:project.skirmish->starts) {
        const auto* type=rts::find_type(*project.skirmish,a.type);
        const int x=a.cell.x-origin.x,y=a.cell.y-origin.y;
        if(type && rts::is_naval(type->behavior) && x>=0 && y>=0 && x<stamp.width && y<stamp.height &&
           stamp.cells[y*stamp.width+x].tile!=Tile::water) {
            error="Move ships away from the stamp before replacing water with land.";
            return false;
        }
    }
    if (std::ranges::any_of(mission_landmarks(project), submerged)) {
        error = "Water would cover a waypoint, skirmish start or deposit.";
        return false;
    }
    for (const auto& item : project.placements) if (submerged(item.cell)) {
        error = "Water would cover placement " + std::to_string(item.id) + ". Move the placement or stamp.";
        return false;
    }
    for (const auto& wave : project.waves) if (submerged(wave.entry)) {
        error = "Water would cover the wave entry at (" + std::to_string(wave.entry.x) + ", " +
                std::to_string(wave.entry.y) + "). Move the entry or stamp.";
        return false;
    }
    return true;
}

bool paste_terrain(Project& project, Cell origin, const TerrainStamp& stamp, std::string& error) {
    // Validate all affected cells first. The copy writes only existing Terrain
    // records and never allocates or changes placements, waves or mission data.
    if (!can_paste_terrain(project, origin, stamp, error)) return false;
    for (int y = 0; y < stamp.height; ++y)
        std::copy_n(stamp.cells.begin() + y * stamp.width, stamp.width,
                    project.terrain.begin() + project.index({origin.x, origin.y + y}));
    return true;
}

} // namespace sy
