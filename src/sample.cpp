#include "sample.hpp"

namespace sy {

Project make_blank_yard() {
    Project project;
    project.title = "New yard";
    project.deadline_ticks = 180 * ticks_per_second;
    project.charge_ticks = 90 * ticks_per_second;
    project.terrain.resize(static_cast<std::size_t>(project.width * project.height));
    for (int y = 0; y < project.height; ++y) {
        for (int x = 0; x < project.width; ++x) {
            if (x == 0 || y == 0 || x == project.width - 1 || y == project.height - 1)
                project.terrain[project.index({x, y})].tile = Tile::water;
        }
    }
    project.placements = {{1, Actor::train, {16, 12}}};
    return project;
}

Project make_brinehook() {
    Project project;
    project.terrain.resize(static_cast<std::size_t>(project.width * project.height));
    const auto set = [&](int x, int y, Tile tile, int elevation = 0, bool low = false) {
        project.terrain[project.index({x, y})] = {tile, static_cast<std::uint8_t>(elevation), low};
    };
    for (int y = 0; y < project.height; ++y) {
        for (int x = 0; x < project.width; ++x) {
            const bool coast = x == 0 || y == 0 || x == 31 || y == 23 || (x < 4 && y > 19);
            const bool lawn = ((x * 31 + y * 19 + x * y * 7) % 11 < 3);
            set(x, y, coast ? Tile::water : (lawn ? Tile::grass : Tile::dirt));
        }
    }

    for (int x = 2; x <= 29; ++x) {
        for (int y = 6; y <= 11; ++y)
            set(x, y, Tile::concrete);
        set(x, 7, Tile::rail);
        set(x, 9, Tile::rail);
        set(x, 16, Tile::road, 0, x >= 8 && x <= 18);
        set(x, 17, Tile::road, 0, x >= 8 && x <= 18);
        if (x >= 4 && x <= 28)
            set(x, 21, Tile::road);
    }
    for (int y = 2; y <= 21; ++y) {
        set(4, y, y == 7 || y == 9 ? Tile::rail : Tile::road);
        set(27, y, y == 7 || y == 9 ? Tile::rail : Tile::road);
    }
    for (int x = 10; x <= 15; ++x)
        for (int y = 3; y <= 5; ++y)
            set(x, y, Tile::concrete, 1);
    for (int x = 10; x <= 16; ++x)
        set(x, 15, Tile::water);
    for (int x = 22; x <= 26; ++x)
        for (int y = 12; y <= 15; ++y)
            set(x, y, Tile::concrete);

    project.placements = {
        {1, Actor::train, {23, 9}},
        {2, Actor::gantry, {22, 7}},
        {3, Actor::pump, {14, 19}},
        {4, Actor::sentry, {18, 5}},
        {5, Actor::breaker, {19, 12}},
        {6, Actor::walker, {20, 12}},
        {7, Actor::crawler, {11, 16}},
        {8, Actor::scout, {24, 14}},
        {9, Actor::shed, {12, 4}},
        {10, Actor::shed, {7, 11}},
        {11, Actor::shed, {25, 19}},
        {12, Actor::crate, {15, 11}},
        {13, Actor::crate, {6, 13}},
        {14, Actor::crate, {22, 14}},
        {15, Actor::crate, {10, 20}},
        {16, Actor::crate, {28, 11}},
        {17, Actor::crate, {25, 4}},
    };

    const auto wave = [&](int seconds, Actor actor, Cell entry) {
        project.waves.push_back({seconds * ticks_per_second, actor, entry});
    };
    wave(60, Actor::raider, {2, 16});
    wave(63, Actor::raider, {2, 17});
    wave(165, Actor::raider, {4, 2});
    wave(168, Actor::raider, {5, 2});
    wave(270, Actor::raider, {2, 16});
    wave(272, Actor::raider, {4, 2});
    wave(275, Actor::raider, {5, 2});
    wave(390, Actor::enemy_walker, {2, 16});
    wave(495, Actor::raider, {27, 2});
    wave(496, Actor::enemy_walker, {30, 9});
    wave(497, Actor::raider, {28, 2});
    return project;
}

const wchar_t* actor_name(Actor kind) {
    switch (kind) {
    case Actor::walker: return L"Combat walker";
    case Actor::crawler: return L"Repair crawler";
    case Actor::scout: return L"Scout vehicle";
    case Actor::train: return L"Train";
    case Actor::gantry: return L"Charging gantry";
    case Actor::pump: return L"Pump station";
    case Actor::sentry: return L"Sentry";
    case Actor::breaker: return L"Power switch";
    case Actor::raider: return L"Hostile vehicle";
    case Actor::enemy_walker: return L"Hostile walker";
    case Actor::shed: return L"Field shelter";
    case Actor::crate: return L"Crate";
    }
    return L"Unknown";
}

} // namespace sy
