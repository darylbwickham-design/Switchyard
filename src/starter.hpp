#pragma once

#include "look.hpp"
#include "model.hpp"

#include <array>
#include <string_view>

namespace sy {

enum class Starter { blank, copper_mesa, white_pass, juniper_valley, relay_crossing, canyon_escort, brinehook, signal_hill, frontier };

struct StarterInfo {
    Starter id;
    std::string_view key, title, description;
};

inline constexpr std::array starters{
    StarterInfo{Starter::blank, "blank", "Blank field", "An empty map with a neutral landscape."},
    StarterInfo{Starter::frontier, "frontier", "Dust Meridian", "Build a base, mine ore, produce an army and destroy rival headquarters."},
    StarterInfo{Starter::copper_mesa, "copper-mesa", "Copper Mesa", "Clear enemy patrols in a dry canyon."},
    StarterInfo{Starter::white_pass, "white-pass", "White Pass", "Keep a squad alive through a winter assault."},
    StarterInfo{Starter::juniper_valley, "juniper-valley", "Juniper Valley", "Hold three river crossings on a 160-by-96 map."},
    StarterInfo{Starter::relay_crossing, "relay-crossing", "Relay Crossing", "Activate a relay, open a crossing, and reach an extraction pad."},
    StarterInfo{Starter::canyon_escort, "canyon-escort", "Canyon Escort", "Open the gate and guide a waypoint-driven escort past an enemy patrol."},
    StarterInfo{Starter::brinehook, "brinehook", "Brinehook", "Evacuate a harbor terminal under attack."},
    StarterInfo{Starter::signal_hill, "signal-hill", "Signal Hill", "Defend a tidal junction and switch its power feeds."}
};

struct StarterMap {
    Project project;
    SceneLook look;
};

StarterMap make_starter(Starter starter);
SceneLook default_project_look(const Project& project);

} // namespace sy
