#include "content.hpp"
#include "map_edit.hpp"
#include "starter.hpp"

#include <algorithm>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace sy;

void require(bool condition, std::string_view message) {
    if (!condition) throw std::runtime_error(std::string(message));
}

void resize_terrain() {
    auto project = make_starter(Starter::blank).project;
    std::string error;
    require(resize_map(project, {5, 3, Tile::water}, error), error);
    const Terrain ridge{Tile::dirt, 3, true};
    project.terrain[project.index({4, 2})] = ridge;
    project.placements.push_back({1, Actor::scout, {4, 2}});
    project.waves.push_back({30, Actor::raider, {3, 2}});
    const auto original = project;
    const auto preview = inspect_map_resize(project, {7, 2, Tile::water});
    require(preview.added == 4 && preview.cropped == 5 && preview.placements_outside == 1 && preview.waves_outside == 1,
            "Mixed expansion and shrink preview was incorrect.");
    require(!resize_map(project, {7, 2, Tile::water}, error) && project == original,
            "A resize that crops mission entries must preserve the current project.");
    require(!resize_map(project, {max_map_size + 1, 1, Tile::water}, error) && project == original,
            "An unsupported axis was accepted.");
    require(resize_map(project, {max_map_size, 97, Tile::water}, error), error);
    require(project.terrain[project.index({4, 2})] == ridge, "A terrain cell changed after row stride was expanded.");
    require(project.terrain[project.index({5, 0})] == Terrain{Tile::water} &&
            project.terrain[project.index({1, 3})] == Terrain{Tile::water} &&
            project.terrain[project.index({max_map_size - 1, 96})] == Terrain{Tile::water},
            "New cells did not receive the chosen surface.");
    require(project.placements == original.placements && project.waves == original.waves, "Map objects moved on expansion.");
    require(validate(project, error), error);
    require(resize_map(project, {5, 3, Tile::concrete}, error) && project == original,
            "Resizing down to the original bounds changed surviving content.");
}

void geometric_brushes() {
    const auto line = map_line({0, 0}, {255, 96});
    require(line.size() == 256 && line.front() == Cell{0, 0} && line.back() == Cell{255, 96},
            "Long line did not include both endpoints.");
    for (std::size_t i = 1; i < line.size(); ++i)
        require(line[i].x == line[i - 1].x + 1 && line[i].y >= line[i - 1].y && line[i].y <= line[i - 1].y + 1,
                "Long line skipped a column or row.");
    const auto reversed = map_line({7, 14}, {3, 2});
    require(reversed.size() == 13 && reversed.front() == Cell{7, 14} && reversed.back() == Cell{3, 2},
            "Steep line failed in the reverse direction.");
    const auto rectangle = map_rectangle({255, 2}, {1, 0});
    require(rectangle.size() == 765 && rectangle.front() == Cell{1, 0} && rectangle.back() == Cell{255, 2},
            "An opposite-corner rectangle did not include the full area.");

    auto project = make_starter(Starter::blank).project;
    std::string error;
    require(resize_map(project, {max_map_size, max_map_size, Tile::grass}, error), error);
    for (int y = 0; y < project.height; ++y) project.terrain[project.index({17, y})].elevation = 1;
    const auto area = contiguous_terrain(project, {0, 0});
    require(area.size() == static_cast<std::size_t>(17 * project.height) &&
            std::ranges::all_of(area, [](Cell cell) { return cell.x < 17; }), "Fill crossed an elevation boundary.");
    const auto other_bank = contiguous_terrain(project, {255, 255});
    require(other_bank.size() == static_cast<std::size_t>((project.width - 18) * project.height), "Large fill left gaps.");
    require(contiguous_terrain(project, {-1, 0}).empty(), "An out-of-bounds fill returned cells.");
}

void terrain_stamps() {
    auto source = make_starter(Starter::blank).project;
    std::string error;
    require(resize_map(source, {7, 5, Tile::grass}, error), error);
    const Terrain a{Tile::road, 1, true}, b{Tile::grass, 2}, c{Tile::dirt, 3},
                  d{Tile::concrete, 4}, e{Tile::rail, 7}, f{Tile::water};
    const TerrainStamp original{3, 2, {a, b, c, d, e, f}};
    source.placements.push_back({7, Actor::scout, {3, 2}});
    source.waves.push_back({53, Actor::raider, {4, 2}});
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 3; ++x)
            source.terrain[source.index({2 + x, 2 + y})] = original.cells[y * 3 + x];
    auto copied = copy_terrain_region(source, {4, 3}, {2, 2});
    require(copied == original, "Copy did not preserve terrain in reversed corners.");
    require(copy_terrain_region(source, {2, 2}, {2, 2}) == TerrainStamp{1, 1, {a}}, "Single-cell copy failed.");
    require(!copy_terrain_region(source, {-1, 0}, {1, 1}) && !copy_terrain_region(source, {1, 1}, {7, 0}),
            "Copy silently clipped invalid coordinates.");
    auto& stamp = *copied;
    rotate_terrain_stamp(stamp);
    require(stamp == TerrainStamp{2, 3, {d, a, e, b, f, c}}, "Clockwise rotation was incorrect.");
    mirror_terrain_stamp(stamp);
    require(stamp == TerrainStamp{2, 3, {a, d, b, e, c, f}}, "Mirror did not reverse the X axis.");
    mirror_terrain_stamp(stamp);
    for (int i = 0; i < 3; ++i) rotate_terrain_stamp(stamp);
    require(stamp == original, "Four rotations and two mirrors changed terrain.");
    source.terrain[source.index({2, 2})] = {};
    require(stamp == original, "Copied cells still refer to the source map.");

    auto dest = make_starter(Starter::blank).project;
    require(resize_map(dest, {6, 9, Tile::grass}, error), error);
    dest.placements.push_back({43, Actor::walker, {3, 7}});
    dest.waves.push_back({45, Actor::raider, {4, 8}});
    const auto before = dest;
    const auto reject = [&](Cell origin, const TerrainStamp& patch, std::string_view reason) {
        require(!can_paste_terrain(dest, origin, patch, error) && error.find(reason) != std::string::npos,
                "Bad stamp preview did not report the expected problem.");
        auto message = error;
        require(!paste_terrain(dest, origin, patch, error) && error == message && dest == before,
                "Rejected paste wrote partial data or disagreed with preview.");
    };
    reject({1, 6}, stamp, "placement 43");
    reject({2, 7}, stamp, "wave entry");
    reject({4, 7}, stamp, "fits");
    reject({3, 8}, stamp, "fits");
    reject({-1, 4}, stamp, "fits");
    reject({std::numeric_limits<int>::max(), 0}, stamp, "fits");
    reject({0, 0}, {}, "rectangle");
    reject({0, 0}, TerrainStamp{2, 2, {a, b}}, "rectangle");
    reject({0, 0}, TerrainStamp{1, 1, {{Tile::road, 8}}}, "elevation");
    require(can_paste_terrain(dest, {3, 7}, stamp, error) && error.empty() && dest == before,
            "Valid stamp preview changed the map.");
    require(paste_terrain(dest, {3, 7}, stamp, error), error);
    auto expected = before;
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 3; ++x)
            expected.terrain[expected.index({3 + x, 7 + y})] = original.cells[y * 3 + x];
    require(dest == expected && validate(dest, error), "Cross-map paste affected non-terrain data or used the wrong stride.");

    auto big = make_starter(Starter::blank).project;
    require(resize_map(big, {max_map_size, max_map_size, Tile::grass}, error), error);
    const Cell last{max_map_size - 1, max_map_size - 1};
    big.terrain[big.index(last)] = a;
    auto whole = copy_terrain_region(big, {0, 0}, last);
    require(whole && whole->cells.size() == big.terrain.size(), "Full-size stamp was truncated.");
    rotate_terrain_stamp(*whole);
    require(paste_terrain(big, {0, 0}, *whole, error) && big.terrain[big.index({0, last.y})] == a,
            "Full-size stamp failed at the last row.");
}
void preserve_scenario_landmarks() {
    std::string error;
    const TerrainStamp water{1, 1, {{Tile::water}}};
    auto mission = make_starter(Starter::canyon_escort).project;
    const auto original = mission;
    require(!resize_map(mission, {36, 15, Tile::grass}, error) && original == mission,
            "Resize discarded a waypoint.");
    require(!paste_terrain(mission, {16, 11}, water, error) && original == mission,
            "Water paste flooded a waypoint.");
    auto rts = make_starter(Starter::frontier).project;
    const auto saved = rts;
    for (auto cell : {saved.skirmish->starts.front().cell, saved.skirmish->deposits.front().cell}) {
        require(!can_paste_terrain(rts, cell, water, error) &&
                !paste_terrain(rts, cell, water, error) && saved == rts,
                "A water stamp replaced a base or ore deposit.");
    }
    require(!resize_map(rts, {24, 24, Tile::grass}, error) && saved == rts,
            "Resize cropped a skirmish start.");
}
} // namespace

int main() try {
    resize_terrain();
    geometric_brushes();
    terrain_stamps();
    preserve_scenario_landmarks();
    std::cout << "Map resizing, terrain strokes and atomic terrain stamps verified\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
