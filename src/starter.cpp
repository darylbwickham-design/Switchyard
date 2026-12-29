#include "starter.hpp"
#include "mission_demo.hpp"

#include "sample.hpp"
#include "variant.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace sy {
namespace {

Project map(std::string title, int width, int height, int seconds, ObjectiveMode mode) {
    Project project;
    project.title = std::move(title);
    project.width = width;
    project.height = height;
    project.deadline_ticks = seconds * ticks_per_second;
    project.charge_ticks = project.deadline_ticks / 2;
    project.objective = mode;
    project.terrain.assign(static_cast<std::size_t>(width * height), Terrain{Tile::grass});
    return project;
}

void paint(Project& project, int x, int y, Tile tile, int elevation = 0) {
    project.terrain[project.index({x, y})] = {tile, static_cast<std::uint8_t>(elevation), false};
}

Project frontier() {
    auto p = map("Dust Meridian", 72, 48, 1800, ObjectiveMode::elimination);
    for (int y = 0; y < p.height; ++y) {
        for (int x = 0; x < p.width; ++x) {
            const int bank = x < 36 ? x : 71 - x;
            const int row = x < 36 ? y : 47 - y;
            const int rock = std::abs(bank - 23) + std::abs(row - 15);
            const int rim = std::max(0, 7 - std::min(bank, std::min(y, 47-y)));
            const int depth = std::max(rim / 2, std::clamp(6 - rock, 0, 3));
            const bool scrub = (bank * 23 + row * 7 + row * bank) % 29 < 4;
            paint(p, x, y, scrub ? Tile::grass : Tile::dirt, depth);
            if (bank >= 34 - (row / 7) % 2) paint(p, x, y, Tile::water);
            const bool causeway = std::abs(row-9) <= 1 || std::abs(row-38) <= 1;
            if ((bank >= 21 && causeway) || (bank >= 12 && row >= 22 && row <= 25))
                paint(p, x, y, Tile::road);
            if (bank >= 9 && bank <= 16 && row >= 21 && row <= 27) paint(p, x, y, Tile::concrete);
        }
    }
    p.skirmish = rts::defaults(p);
    return p;
}

Project mesa() {
    auto p = map("Copper Mesa", 32, 24, 105, ObjectiveMode::elimination);
    for (int y = 0; y < p.height; ++y) {
        for (int x = 0; x < p.width; ++x) {
            const bool rock = (x * 11 + y * 13 + x * y * 3) % 21 < 4;
            paint(p, x, y, rock ? Tile::grass : Tile::dirt);
        }
    }
    // An escarpment creates two ground routes around a high central plateau.
    for (int y = 7; y < 19; ++y) {
        for (int x = 13; x < 20; ++x) {
            if ((x == 13 || x == 19) && (y <= 8 || y >= 17)) continue;
            const int elevation = x >= 15 && x <= 17 && y >= 9 && y <= 16 ? 3 : 2;
            paint(p, x, y, Tile::dirt, elevation);
        }
    }
    for (int x = 2; x < 30; ++x) {
        const int upper = x < 10 ? 5 : x > 21 ? 6 : 4;
        const int lower = x < 10 ? 19 : x > 21 ? 21 : 20;
        paint(p, x, upper, Tile::road);
        paint(p, x, lower, Tile::road);
    }
    for (const int y : {5, 19}) paint(p, 10, y, Tile::road);
    for (const int y : {4, 5, 20}) paint(p, 22, y, Tile::road);
    for (int x = 3; x < 10; ++x)
        for (int y = 9; y < 16; ++y)
            if ((x + y) % 7 != 0) paint(p, x, y, Tile::concrete);
    for (int y = 9; y < 17; ++y)
        for (int x = 24; x < 29; ++x)
            paint(p, x, y, (x + y) % 5 ? Tile::road : Tile::dirt);
    p.placements = {
        {1, Actor::walker, {8, 10}}, {2, Actor::walker, {8, 14}},
        {3, Actor::crawler, {5, 11}}, {4, Actor::scout, {6, 14}},
        {5, Actor::sentry, {10, 12}},
        {6, Actor::shed, {4, 9}}, {7, Actor::shed, {4, 15}},
        {8, Actor::crate, {9, 8}}, {9, Actor::crate, {10, 17}},
        {10, Actor::raider, {25, 8}}, {11, Actor::raider, {26, 18}},
        {12, Actor::enemy_walker, {27, 12}},
        {13, Actor::shed, {28, 10}}, {14, Actor::crate, {25, 14}},
        {15, Actor::crate, {27, 15}}, {16, Actor::crate, {17, 13}},
    };
    p.waves = {
        {18 * ticks_per_second, Actor::raider, {28, 5}},
        {29 * ticks_per_second, Actor::enemy_walker, {28, 20}},
        {32 * ticks_per_second, Actor::raider, {29, 21}},
    };
    return p;
}

Project pass() {
    auto p = map("White Pass", 30, 25, 90, ObjectiveMode::survival);
    for (int y = 0; y < p.height; ++y) {
        const int stream = 15 + (y / 5) % 3;
        for (int x = 0; x < p.width; ++x) {
            const bool bank = x == stream || x == stream - 1;
            const bool wooded = (x * 19 + y * 25 + x * y) % 17 < 9;
            int height = 0;
            if (x < 9 && y < 7) height = std::min(3, std::min((9 - x) / 2, (7 - y) / 2));
            if (x > 21 && y > 17) height = std::min(3, std::min((x - 20) / 2, (y - 16) / 2));
            paint(p, x, y, bank ? Tile::water : wooded ? Tile::grass : Tile::dirt, height);
        }
    }
    // The river's traversable crossings are independent of the look preset.
    for (const auto y : {6, 7, 16, 17})
        for (int x = 9; x <= 23; ++x)
            paint(p, x, y, Tile::road);
    for (int x = 4; x <= 11; ++x)
        for (int y = 10; y <= 14; ++y)
            paint(p, x, y, Tile::concrete);
    for (int y = 8; y <= 15; ++y)
        paint(p, 10, y, Tile::road);
    p.placements = {
        {1, Actor::walker, {10, 8}}, {2, Actor::walker, {11, 15}},
        {3, Actor::crawler, {7, 11}}, {4, Actor::scout, {9, 14}},
        {5, Actor::sentry, {12, 10}}, {6, Actor::sentry, {12, 14}},
        {7, Actor::shed, {5, 12}}, {8, Actor::shed, {8, 10}},
        {9, Actor::shed, {22, 11}}, {10, Actor::crate, {6, 10}},
        {11, Actor::crate, {6, 14}}, {12, Actor::crate, {23, 10}},
        {13, Actor::raider, {24, 6}},
    };
    p.waves = {
        {12 * ticks_per_second, Actor::raider, {25, 17}},
        {26 * ticks_per_second, Actor::enemy_walker, {24, 6}},
        {35 * ticks_per_second, Actor::raider, {25, 16}},
        {51 * ticks_per_second, Actor::enemy_walker, {24, 7}},
        {62 * ticks_per_second, Actor::raider, {25, 17}},
        {72 * ticks_per_second, Actor::enemy_walker, {25, 16}},
    };
    return p;
}

int valley_soil(int x, int y) {
    constexpr int spacing = 9;
    const auto sample = [](int u, int v) {
        auto key = static_cast<std::uint32_t>(u * 12143 + v * 9431 + 2357);
        key = (key ^ (key >> 16)) * 0x7feb352dU;
        return static_cast<int>((key ^ (key >> 15)) & 255U);
    };
    const int u = x / spacing, v = y / spacing;
    const int a = x % spacing, b = y % spacing;
    const int north = (spacing - a) * sample(u, v) + a * sample(u + 1, v);
    const int south = (spacing - a) * sample(u, v + 1) + a * sample(u + 1, v + 1);
    return ((spacing - b) * north + b * south) / (spacing * spacing);
}

int valley_hill(int x, int y, Cell peak, int width, int height) {
    const int dx = x - peak.x, dy = y - peak.y;
    return std::max(0, 5 - dx * dx * 5 / (width * width) - dy * dy * 5 / (height * height));
}

Project valley() {
    auto p = map("Juniper Valley", 160, 96, 180, ObjectiveMode::survival);
    const auto river = [](int y) {
        constexpr int centers[]{75, 73, 77, 82, 85, 80, 74, 69, 70, 76, 83, 83, 75};
        const int segment = y / 8, fraction = y % 8;
        return (centers[segment] * (8 - fraction) + centers[segment + 1] * fraction) / 8;
    };
    for (int y = 0; y < p.height; ++y) {
        for (int x = 0; x < p.width; ++x) {
            const int from_river = std::abs(x - river(y));
            const int bank = y >= 32 && y <= 42 ? 4 : 2;
            const int height = std::max({valley_hill(x, y, {19, 13}, 28, 16),
                                         valley_hill(x, y, {133, 81}, 26, 12),
                                         valley_hill(x, y, {151, 73}, 12, 19)});
            const bool dry = from_river <= bank + 2 || valley_soil(x, y) > (height > 1 ? 156 : 178);
            const auto surface = from_river <= bank ? Tile::water : dry ? Tile::dirt : Tile::grass;
            paint(p, x, y, surface, height);
        }
    }
    constexpr std::array road_extents{Cell{39, 123}, Cell{32, 125}, Cell{45, 121}};
    constexpr std::array crossings{21, 47, 72};
    for (std::size_t i = 0; i < crossings.size(); ++i) {
        const auto crossing = crossings[i];
        const auto extent = road_extents[i];
        for (int y = crossing - 1; y <= crossing + (i == 1 ? 2 : 1); ++y) {
            for (int x = extent.x; x < extent.y; ++x) paint(p, x, y, Tile::road);
        }
        for (int y = crossing - 4; y <= crossing + 4; ++y) {
            for (int x = 56; x <= 63; ++x) paint(p, x, y, Tile::concrete);
        }
    }
    for (int y = 20; y <= 73; ++y) {
        const int west = y < 46 ? 42 - (y - 20) / 4 : 36 + (y - 46) / 2;
        const int east = y < 48 ? 115 - (y - 20) / 7 : 111 + (y - 48) / 5;
        for (int x = west; x <= west + 1; ++x) paint(p, x, y, Tile::road);
        for (int x = east; x <= east + 1; ++x) paint(p, x, y, Tile::road);
    }
    p.placements = {
        {1, Actor::walker, {61, 47}}, {2, Actor::walker, {60, 21}}, {3, Actor::walker, {61, 72}},
        {4, Actor::scout, {55, 48}}, {5, Actor::crawler, {56, 48}}, {6, Actor::scout, {57, 73}},
        {7, Actor::sentry, {63, 19}}, {8, Actor::sentry, {63, 45}}, {9, Actor::sentry, {63, 70}},
        {10, Actor::shed, {58, 18}}, {11, Actor::shed, {57, 44}}, {12, Actor::shed, {58, 69}},
        {13, Actor::crate, {55, 23}}, {14, Actor::crate, {55, 50}}, {15, Actor::crate, {55, 74}},
        {16, Actor::raider, {95, 47}}, {17, Actor::raider, {107, 21}}, {18, Actor::enemy_walker, {105, 72}},
        {19, Actor::shed, {119, 26}}, {20, Actor::shed, {119, 51}}, {21, Actor::shed, {119, 68}},
    };
    p.waves = {
        {16 * ticks_per_second, Actor::raider, {116, 20}},
        {28 * ticks_per_second, Actor::enemy_walker, {115, 47}},
        {39 * ticks_per_second, Actor::raider, {119, 72}},
        {57 * ticks_per_second, Actor::enemy_walker, {113, 21}},
        {68 * ticks_per_second, Actor::raider, {118, 46}},
        {83 * ticks_per_second, Actor::raider, {118, 20}},
        {95 * ticks_per_second, Actor::enemy_walker, {115, 73}},
        {104 * ticks_per_second, Actor::raider, {115, 47}},
        {112 * ticks_per_second, Actor::enemy_walker, {115, 46}},
        {119 * ticks_per_second, Actor::raider, {117, 71}},
    };
    return p;
}

} // namespace

StarterMap make_starter(Starter starter) {
    switch (starter) {
    case Starter::frontier: return {frontier(), look_preset(LookPreset::desert_mesa)};
    case Starter::copper_mesa: return {mesa(), look_preset(LookPreset::desert_mesa)};
    case Starter::white_pass: return {pass(), look_preset(LookPreset::alpine_pass)};
    case Starter::juniper_valley: return {valley(), look_preset(LookPreset::neutral_plain)};
    case Starter::relay_crossing: return make_relay_crossing();
    case Starter::canyon_escort: return make_canyon_escort();
    case Starter::brinehook: return {make_brinehook(), {}};
    case Starter::signal_hill: return {make_signal_hill(), {}};
    case Starter::blank:
    default: return {map("Untitled map", 64, 48, 180, ObjectiveMode::elimination),
                     look_preset(LookPreset::neutral_plain)};
    }
}

SceneLook default_project_look(const Project& project) {
    return project.objective == ObjectiveMode::evacuation ? SceneLook{} : look_preset(LookPreset::neutral_plain);
}

} // namespace sy
