#include "variant.hpp"

namespace sy {

Project make_signal_hill() {
    Project p;
    p.title = "Signal Hill";
    p.width = 28;
    p.height = 24;
    p.deadline_ticks = 180 * ticks_per_second;
    p.charge_ticks = 90 * ticks_per_second;
    p.transfer_ticks = 3 * ticks_per_second;
    p.flood_ticks = 12 * ticks_per_second;
    p.drain_ticks = 6 * ticks_per_second;
    p.initial_feeds = pump_and_sentry;
    p.terrain.assign(p.width * p.height, Terrain{Tile::water});

    const auto paint = [&](int x0, int y0, int x1, int y1, Tile tile, int z = 0, bool low = false) {
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
                p.terrain[p.index({x, y})] = {tile, static_cast<std::uint8_t>(z), low};
    };

    // The inlet splits the western pump works from the terminal. The two
    // bridges below are the only land links between the two banks.
    paint(0, 2, 5, 19, Tile::grass);
    paint(0, 4, 7, 8, Tile::dirt);
    paint(2, 10, 6, 20, Tile::dirt);
    paint(1, 13, 7, 19, Tile::concrete);
    paint(16, 0, 27, 8, Tile::grass);
    paint(13, 2, 19, 7, Tile::grass, 1);
    paint(14, 3, 17, 5, Tile::concrete, 2);
    paint(14, 8, 25, 18, Tile::dirt);
    paint(16, 10, 24, 20, Tile::concrete);
    paint(20, 21, 22, 22, Tile::concrete);
    paint(14, 12, 15, 13, Tile::water);
    paint(25, 12, 25, 15, Tile::water);

    // High viaduct and service road down to the tidal causeway.
    paint(3, 5, 3, 17, Tile::road);
    paint(0, 5, 5, 6, Tile::road);
    paint(6, 5, 17, 6, Tile::road, 1);
    paint(18, 5, 27, 6, Tile::road);
    paint(17, 8, 18, 17, Tile::road);
    paint(18, 7, 18, 7, Tile::road);
    paint(0, 16, 18, 17, Tile::road);
    paint(7, 16, 13, 17, Tile::road, 0, true);
    paint(4, 18, 6, 19, Tile::concrete);

    // The northbound passenger line runs past a shorter charging siding.
    paint(21, 0, 21, 21, Tile::rail);
    paint(19, 9, 19, 18, Tile::rail);
    paint(23, 6, 23, 19, Tile::road);
    paint(23, 8, 27, 8, Tile::road);
    p.placements = {
        {1, Actor::train, {21, 14}},
        {2, Actor::gantry, {19, 13}},
        {3, Actor::pump, {6, 19}},
        {4, Actor::sentry, {15, 4}},
        {5, Actor::breaker, {16, 10}},
        {6, Actor::walker, {9, 5}},
        {7, Actor::crawler, {5, 16}},
        {8, Actor::scout, {2, 10}},
        {9, Actor::shed, {5, 14}},
        {10, Actor::shed, {24, 3}},
        {11, Actor::shed, {17, 19}},
        {12, Actor::crate, {1, 15}},
        {13, Actor::crate, {7, 14}},
        {14, Actor::crate, {18, 2}},
        {15, Actor::crate, {25, 10}},
        {16, Actor::crate, {24, 18}},
        {17, Actor::crate, {20, 20}},
    };

    // Trucks divert to the sentry when the tide cuts off the causeway.
    // Walkers can wade through it. The east approach bypasses both crossings.
    const auto wave = [&](int seconds, Actor type, Cell entry) {
        p.waves.push_back({seconds * ticks_per_second, type, entry});
    };
    wave(15, Actor::raider, {0, 16});
    wave(18, Actor::raider, {0, 17});
    wave(38, Actor::enemy_walker, {21, 0});
    wave(49, Actor::raider, {27, 8});
    wave(51, Actor::raider, {27, 8});
    wave(79, Actor::enemy_walker, {0, 16});
    wave(81, Actor::raider, {0, 6});
    wave(104, Actor::enemy_walker, {27, 8});
    wave(107, Actor::enemy_walker, {21, 0});
    wave(129, Actor::raider, {0, 16});
    wave(131, Actor::raider, {0, 17});
    wave(145, Actor::enemy_walker, {27, 8});
    wave(147, Actor::raider, {27, 8});
    return p;
}

} // namespace sy
