#pragma once

#include "cell.hpp"

#include <cstdint>
#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

namespace sy {

struct Project;
struct Snapshot;

inline constexpr int mission_max_regions = 64;
inline constexpr int mission_max_objectives = 32;
inline constexpr int mission_max_triggers = 96;
inline constexpr int mission_max_conditions = 12;
inline constexpr int mission_max_actions = 16;
inline constexpr int mission_max_name = 80;
inline constexpr int mission_max_text = 500;
inline constexpr int mission_max_squads = 32;
inline constexpr int mission_max_routes = 32;
inline constexpr int mission_max_squad_members = 32;
inline constexpr int mission_max_waypoints = 32;

enum class MissionCheckKind : std::uint8_t {
    start, time_reached, allies_in_region, enemies_in_region, enemies_absent,
    unit_destroyed, objective_complete, objective_failed, required_complete, squad_route_complete
};

enum class MissionActionKind : std::uint8_t {
    show_objective, complete_objective, fail_objective, block_region, open_region,
    spawn_wave, message, victory, defeat, assign_route, stop_squad
};

enum class MissionObjectiveStatus : std::uint8_t { hidden, active, complete, failed };

struct MissionRegion {
    std::uint32_t id{};
    std::string name;
    Cell from{}, to{}; // inclusive corners, normalized in map coordinates
    bool contains(Cell cell) const noexcept {
        return cell.x >= from.x && cell.x <= to.x && cell.y >= from.y && cell.y <= to.y;
    }
    friend bool operator==(const MissionRegion&, const MissionRegion&) = default;
};

struct MissionObjective {
    std::uint32_t id{};
    std::string title, description;
    bool required{true}, initially_visible{true};
    friend bool operator==(const MissionObjective&, const MissionObjective&) = default;
};

struct MissionCheck {
    MissionCheckKind kind{MissionCheckKind::start};
    std::uint32_t target{};
    int ticks{};
    friend bool operator==(const MissionCheck&, const MissionCheck&) = default;
};

struct MissionAction {
    MissionActionKind kind{MissionActionKind::message};
    std::uint32_t target{};
    std::string text;
    std::uint32_t argument{}; // Route ID for Assign route.
    friend bool operator==(const MissionAction&, const MissionAction&) = default;
};

struct MissionTrigger {
    std::uint32_t id{};
    std::string name;
    MissionCheck event;
    int hold_ticks{};
    std::vector<MissionCheck> conditions;
    std::vector<MissionAction> actions;
    friend bool operator==(const MissionTrigger&, const MissionTrigger&) = default;
};

struct MissionSquad {
    std::uint32_t id{};
    std::string name;
    std::vector<std::uint32_t> members; // Stable actor IDs, including declared waves.
    friend bool operator==(const MissionSquad&, const MissionSquad&) = default;
};

struct MissionRoute {
    std::uint32_t id{};
    std::string name;
    bool loop{};
    std::vector<Cell> points;
    friend bool operator==(const MissionRoute&, const MissionRoute&) = default;
};

struct MissionDocument {
    std::string briefing;
    std::vector<MissionRegion> regions;
    std::vector<MissionObjective> objectives;
    std::vector<MissionTrigger> triggers; // order at each completed tick
    std::vector<MissionSquad> squads;
    std::vector<MissionRoute> routes;
    friend bool operator==(const MissionDocument&, const MissionDocument&) = default;
};

struct MissionRouteOrder {
    std::uint32_t actor{}, route{}, waypoint{};
    int radius{};
    bool finished{};
    friend bool operator==(const MissionRouteOrder&, const MissionRouteOrder&) = default;
};

struct MissionState {
    std::vector<MissionObjectiveStatus> objectives;
    std::vector<int> held;
    std::vector<std::uint8_t> fired, blocked;
    std::uint32_t message_trigger{}; // both are zero until a notice is shown
    std::uint32_t message_action{};  // one-based action index in the trigger
    int message_tick{};
    std::vector<MissionRouteOrder> route_orders; // Sorted by stable actor ID.
    friend bool operator==(const MissionState&, const MissionState&) = default;
};

struct MissionRouteCommand {
    std::uint32_t squad{}, route{}; // Zero route cancels patrol or station holding.
    friend bool operator==(const MissionRouteCommand&, const MissionRouteCommand&) = default;
};

struct MissionUpdate {
    bool regions_changed{};
    std::vector<std::uint32_t> waves;
    std::optional<bool> victory;
    std::vector<MissionRouteCommand> route_commands;
};

bool validate_mission_document(const Project&, std::string& error);
bool read_mission_document(std::istream&, MissionDocument&, std::string& error);
std::string serialize_mission_document(const MissionDocument&);

MissionState initial_mission_state(const MissionDocument&);
MissionUpdate step_visual_mission(const MissionDocument&, MissionState&, Snapshot&);
const MissionAction* current_mission_message(const MissionDocument&, const MissionState&) noexcept;

} // namespace sy
