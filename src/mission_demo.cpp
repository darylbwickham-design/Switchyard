#include "mission_demo.hpp"

#include <cstdlib>
#include <utility>

namespace sy {

StarterMap make_relay_crossing() {
    Project project;
    project.title = "Relay Crossing";
    project.width = 36;
    project.height = 22;
    project.deadline_ticks = 60 * ticks_per_second;
    project.objective = ObjectiveMode::survival;
    project.terrain.assign(static_cast<std::size_t>(project.width * project.height), Terrain{Tile::dirt});
    for (int y = 0; y < project.height; ++y) {
        const int bend = (y / 5) % 2;
        for (int x = 0; x < project.width; ++x) {
            auto& cell = project.terrain[project.index({x, y})];
            if (x >= 16 + bend && x <= 17 + bend) cell.tile = Tile::water;
            else if ((x * 37 + y * 17 + x * y) % 27 < 5) cell.tile = Tile::grass;
            if (x >= 2 && x <= 33 && y >= 10 && y <= 12) cell.tile = Tile::road;
            const int slope = 7 - std::abs(x - 10) - std::abs(y - 4);
            if (slope > 0) cell.elevation = static_cast<std::uint8_t>(slope / 2);
        }
    }
    for (const int pad : {5, 26}) {
        for (int y = 9; y <= 13; ++y)
            for (int x = pad; x < pad + 4; ++x) project.terrain[project.index({x, y})].tile = Tile::concrete;
    }
    project.placements = {
        {1, Actor::walker, {4, 11}}, {2, Actor::crawler, {4, 13}}, {3, Actor::scout, {3, 9}},
        {4, Actor::shed, {6, 9}}, {5, Actor::crate, {7, 13}},
        {6, Actor::shed, {28, 9}}, {7, Actor::shed, {29, 13}}, {8, Actor::crate, {30, 10}},
    };
    project.waves = {{-1, Actor::raider, {23, 11}, 9}};
    project.id_high_water = 9;
    using enum MissionCheckKind;
    using enum MissionActionKind;
    project.mission = MissionDocument{
        "A washed-out canyon road has stranded the survey team. Bring a mobile allied unit to the relay at the west station, "
        "then reach the landing site beyond the east crossing.",
        {{1, "West relay pad", {6, 10}, {8, 12}},
         {2, "Crossing barrier", {15, 10}, {18, 12}},
         {3, "East landing pad", {26, 10}, {28, 12}}},
        {{1, "Activate the west relay", "Hold the west station's concrete pad for two seconds.", true, true},
         {2, "Reach the east landing pad", "Send a mobile allied unit to the concrete pad beyond the river.", true, false},
         {3, "Stop the canyon patrol", "Destroy the hostile vehicle approaching the crossing.", false, false}},
        {
            {1, "Hold the gate shut", {start}, 0, {},
             {{block_region, 2, {}}, {message, 0, "The crossing is locked. Move a unit to the west relay pad."}}},
            {2, "Relay handshake", {allies_in_region, 1}, 2 * ticks_per_second, {},
             {{complete_objective, 1, {}}, {open_region, 2, {}}, {show_objective, 2, {}}, {show_objective, 3, {}},
              {spawn_wave, 9, {}}, {message, 0, "Crossing open. The signal drew a patrol from the east."}}},
            {3, "Patrol cleared", {unit_destroyed, 9}, 0, {},
             {{complete_objective, 3, {}}}},
            {4, "Survey team extracted", {allies_in_region, 3}, 0, {{objective_complete, 1}},
             {{complete_objective, 2, {}}, {message, 0, "Landing pad secure. The survey team is clear."}, {victory, 0, {}}}},
            {5, "Extraction window closed", {time_reached, 0, 55 * ticks_per_second}, 0, {},
             {{fail_objective, 1, {}}, {fail_objective, 2, {}},
              {message, 0, "The extraction window closed before the team reached the landing pad."}, {defeat, 0, {}}}},
        }
    };
    return {std::move(project), look_preset(LookPreset::desert_mesa)};
}

StarterMap make_canyon_escort() {
    auto result = make_relay_crossing();
    auto& project = result.project;
    project.title = "Canyon Escort";
    project.deadline_ticks = 75 * ticks_per_second;
    using enum MissionCheckKind;
    using enum MissionActionKind;
    project.mission = MissionDocument{
        "The survey escort is waiting west of the river. Send your scout to the west relay pad. Once it opens the gate, "
        "the walker and repair crawler will cross under their own orders. Use the scout to protect them from the canyon patrol.",
        {{1, "West relay pad", {6, 10}, {8, 12}}, {2, "Crossing barrier", {15, 10}, {18, 12}}},
        {{1, "Open the crossing", "Hold the west relay pad with your scout for two seconds.", true, true},
         {2, "Escort the survey team", "The walker and crawler follow marked waypoints to the east station. Protect them while they travel.", true, false},
         {3, "Stop the canyon patrol", "Destroy the patrol vehicle before the escort reaches the station.", false, false}},
        {
            {1, "Close the gate", {start}, 0, {}, {{block_region, 2, {}}}},
            {2, "Dispatch the escort", {allies_in_region, 1}, 2 * ticks_per_second, {},
             {{complete_objective, 1, {}}, {open_region, 2, {}}, {show_objective, 2, {}}, {show_objective, 3, {}},
              {assign_route, 1, {}, 1}, {spawn_wave, 9, {}}, {assign_route, 2, {}, 2},
              {message, 0, "The escort is moving. Cover the east bank with your scout."}}},
            {3, "Patrol destroyed", {unit_destroyed, 9}, 0, {}, {{complete_objective, 3, {}}}},
            {4, "Escort reached the station", {squad_route_complete, 1}, 0, {},
             {{complete_objective, 2, {}}, {stop_squad, 2, {}},
              {message, 0, "The survey escort has reached the east station."}, {victory, 0, {}}}},
            {5, "Last convoy window", {time_reached, 0, 70 * ticks_per_second}, 0, {},
             {{fail_objective, 1, {}}, {fail_objective, 2, {}},
              {message, 0, "The escort missed the extraction window."}, {defeat, 0, {}}}},
        },
        {{1, "Survey escort", {1, 2}}, {2, "Canyon patrol", {9}}},
        {{1, "East station route", false, {{8, 11}, {16, 11}, {21, 11}, {27, 11}}},
         {2, "East bank loop", true, {{23, 11}, {24, 15}, {27, 16}, {27, 11}}}},
    };
    return result;
}

} // namespace sy
