#include "route_diagnostics.hpp"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <random>
#include <stdexcept>

namespace {
using namespace sy;

void require(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

Project field(int width, int height) {
    Project p;
    p.width = width;
    p.height = height;
    p.terrain.resize(static_cast<std::size_t>(width * height));
    return p;
}

void detours_and_loops() {
    auto p = field(7, 4);
    for (int y = 0; y < 3; ++y) p.terrain[p.index({3, y})].tile = Tile::water;
    p.terrain[p.index({3, 3})] = {Tile::road, 0, true};
    p.placements.push_back({1, Actor::crate, {3, 3}});
    MissionDocument doc;
    doc.routes = {{9, "Sweep", true, {{0, 0}, {6, 0}, {6, 1}, {6, 3}}},
                  {3, "Return", false, {{6, 0}, {0, 0}}},
                  {4, "Wait", false, {{6, 0}}}};
    doc.regions = {{1, "Temporary gate", {3, 3}, {3, 3}}};
    doc.triggers = {{2, "Lock", {MissionCheckKind::start}, 0, {}, {{MissionActionKind::block_region, 1, {}}}}};
    require(find_route_gaps(p, doc).empty(), "A dry detour was blocked by occupancy, flooding or gates.");
    p.terrain[p.index({3, 3})].tile = Tile::water;
    const std::vector<RouteGap> expected{{9, 0, 1}, {9, 3, 0}, {3, 0, 1}};
    require(find_route_gaps(p, doc) == expected && find_route_gaps(p, doc) == expected,
            "Gaps must be deterministic and listed by route, then leg, including the return leg.");
}

void slopes_and_corners() {
    auto p = field(5, 1);
    for (int x = 0; x < 5; ++x) p.terrain[p.index({x, 0})].elevation = static_cast<std::uint8_t>(x);
    MissionDocument doc;
    doc.routes = {{81, "Climb", false, {{0, 0}, {3, 0}, {4, 0}}}};
    require(find_route_gaps(p, doc).empty(), "Several legal climbs must connect distant elevations.");
    p.terrain.back().elevation = 5;
    require(find_route_gaps(p, doc) == std::vector<RouteGap>{{81, 1, 2}}, "Two-level cliff passed.");

    p = field(2, 2);
    p.terrain.front().elevation = 1;
    p.terrain.back().elevation = 2;
    doc.routes = {{82, "Asymmetric corner", true, {{0, 0}, {1, 1}}}};
    require(find_route_gaps(p, doc) == std::vector<RouteGap>{{82, 1, 0}},
            "A legal forward diagonal was missed or its illegal reverse was accepted.");
    p.terrain[1].tile = Tile::water;
    require(find_route_gaps(p, doc) == std::vector<RouteGap>{{82, 0, 1}, {82, 1, 0}},
            "A diagonal cut across a blocked side cell.");
}

void drafts() {
    auto p = field(1, 3);
    p.terrain[1].tile = Tile::water;
    MissionDocument doc;
    doc.routes = {{1, "Empty", true, {}}, {2, "Single", true, {{0, 0}}},
                  {3, "Outside", false, {{0, 0}, {std::numeric_limits<int>::min(), 0}, {0, 2}}},
                  {4, "Water", false, {{0, 0}, {0, 1}, {0, 2}}},
                  {5, "Real gap", false, {{0, 0}, {0, 2}}}};
    require(find_route_gaps(p, doc) == std::vector<RouteGap>{{5, 0, 1}}, "Invalid endpoints hid another gap.");
    doc.routes[4].points.resize(mission_max_waypoints + 1);
    require(find_route_gaps(p, doc).empty(), "Unbounded waypoint data was evaluated.");
    doc.routes[4].points.resize(2);
    p.terrain.pop_back();
    require(find_route_gaps(p, doc).empty(), "A partial terrain vector was used.");
    p.terrain.resize(3);
    p.width = std::numeric_limits<int>::max();
    p.height = std::numeric_limits<int>::max();
    require(find_route_gaps(p, doc).empty(), "Malformed dimensions were accepted.");
    p.width = 0;
    require(find_route_gaps(p, doc).empty(), "Zero width was accepted.");
}

// Independent cell-by-cell search with the simulation's eight directed edges.
bool direct_search(const Project& p, Cell start, Cell target) {
    std::vector<bool> seen(p.terrain.size());
    std::vector<Cell> queue{start};
    seen[p.index(start)] = true;
    for (std::size_t i = 0; i < queue.size(); ++i) {
        const auto from = queue[i];
        if (from == target) return true;
        const auto can_step = [&](Cell to) {
            return p.contains(to) && p.terrain[p.index(to)].tile != Tile::water &&
                std::abs(p.terrain[p.index(from)].elevation - p.terrain[p.index(to)].elevation) <= 1;
        };
        for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
            const Cell to{from.x + x, from.y + y};
            if (!can_step(to) || seen[p.index(to)]) continue;
            if (x && y && (!can_step({from.x, to.y}) || !can_step({to.x, from.y}))) continue;
            seen[p.index(to)] = true;
            queue.push_back(to);
        }
    }
    return false;
}

void compare_searches() {
    std::mt19937 rng(5721);
    for (int pass = 0; pass < 120; ++pass) {
        auto p = field(12, 9);
        std::vector<Cell> land;
        for (int y = 0; y < p.height; ++y) for (int x = 0; x < p.width; ++x) {
            auto& t = p.terrain[p.index({x, y})];
            t.elevation = static_cast<std::uint8_t>(rng() % (3 + pass % 6));
            if (rng() % 7 == 0) t.tile = Tile::water;
            else land.push_back({x, y});
        }
        if (land.empty()) continue;
        MissionDocument doc;
        auto& r = doc.routes.emplace_back(MissionRoute{1, "Test", true, {}});
        for (int i = 0; i < mission_max_waypoints; ++i) r.points.push_back(land[rng() % land.size()]);
        std::vector<RouteGap> expected;
        for (std::size_t i = 0; i < r.points.size(); ++i) {
            const auto next = (i + 1) % r.points.size();
            if (!direct_search(p, r.points[i], r.points[next])) expected.push_back({r.id, i, next});
        }
        require(find_route_gaps(p, doc) == expected, "Component search differs from direct cell search.");
    }
}

void maximum_map() {
    auto p = field(max_map_size, max_map_size);
    for (int y = 0; y < p.height; ++y) p.terrain[p.index({128, y})].tile = Tile::water;
    MissionDocument doc;
    for (unsigned i = 1; i <= mission_max_routes; ++i) {
        auto& points = doc.routes.emplace_back(MissionRoute{i, "Patrol", true, {}}).points;
        for (int j = 0; j < mission_max_waypoints; ++j) points.push_back({j % 2 ? 0 : 255, j});
    }
    const auto start = std::chrono::steady_clock::now();
    const auto gaps = find_route_gaps(p, doc);
    const auto elapsed = std::chrono::steady_clock::now() - start;
    require(gaps.size() == mission_max_routes * mission_max_waypoints, "Full map lost route diagnostics.");
    std::cout << "256 x 256 map, " << gaps.size() << " blocked legs in "
              << std::chrono::duration<double, std::milli>(elapsed).count() << " ms.\n";
}
} // namespace

int main() try {
    detours_and_loops();
    slopes_and_corners();
    drafts();
    compare_searches();
    maximum_map();
    std::cout << "Static route diagnostics passed.\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "Route diagnostics failed. " << e.what() << '\n';
    return 1;
}
