#pragma once

#include "cell.hpp"
#include "mission_document.hpp"
#include "rts.hpp"
#include "realm.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace sy {

inline constexpr int ticks_per_second = 20;
inline constexpr int max_map_size = 256;  // Each axis is independent.
inline constexpr int max_placements = 4096;
// Includes legacy schedules following placement 1,000,000,000.
inline constexpr std::uint32_t max_actor_id = 1'000'001'024u;

enum class Tile : std::uint8_t { dirt, road, rail, water, concrete, grass };
enum class ObjectiveMode : std::uint8_t { evacuation, elimination, survival };
enum class Actor : std::uint8_t {
    walker, crawler, scout, train, gantry, pump, sentry, breaker, raider, enemy_walker, shed, crate
};
inline constexpr std::size_t actor_count = static_cast<std::size_t>(Actor::crate) + 1;

struct ActorStats {
    int hp{};
    int speed{};  // 1/256 cells per tick
    int range{};  // cells
    int damage{}; // repair points for the crawler
    int period{}; // ticks between actions
    friend constexpr bool operator==(const ActorStats&, const ActorStats&) = default;
};

constexpr ActorStats default_actor_stats(Actor actor) {
    switch (actor) {
    case Actor::walker: return {230, 15, 6, 24, 16};
    case Actor::crawler: return {130, 22, 2, 10, 20};
    case Actor::scout: return {90, 31, 4, 7, 18};
    case Actor::train: return {440, 0, 0, 0, 0};
    case Actor::sentry: return {200, 0, 8, 18, 15};
    case Actor::raider: return {105, 24, 3, 9, 30};
    case Actor::enemy_walker: return {220, 14, 5, 16, 36};
    default: return {100, 0, 0, 0, 0};
    }
}

constexpr std::array<ActorStats, actor_count> default_profiles() {
    std::array<ActorStats, actor_count> values{};
    for (std::size_t i = 0; i < values.size(); ++i)
        values[i] = default_actor_stats(static_cast<Actor>(i));
    return values;
}

constexpr bool valid_actor_stats(Actor actor, const ActorStats& stats) {
    const auto defaults = default_actor_stats(actor);
    const auto allowed = [](int value, int base, int maximum) {
        return base == 0 ? value == 0 : value >= 1 && value <= maximum;
    };
    return stats.hp >= 1 && stats.hp <= 10000 &&
           allowed(stats.speed, defaults.speed, 128) &&
           allowed(stats.range, defaults.range, 24) &&
           allowed(stats.damage, defaults.damage, 500) &&
           allowed(stats.period, defaults.period, 1200);
}
enum class Load : std::uint8_t { gantry = 1, pump = 2, sentry = 4 };
constexpr std::uint8_t bit(Load load) { return static_cast<std::uint8_t>(load); }
inline constexpr std::uint8_t charge_and_pump = bit(Load::gantry) | bit(Load::pump);
inline constexpr std::uint8_t charge_and_sentry = bit(Load::gantry) | bit(Load::sentry);
inline constexpr std::uint8_t pump_and_sentry = bit(Load::pump) | bit(Load::sentry);

struct Terrain {
    Tile tile{Tile::dirt};
    std::uint8_t elevation{};
    bool low_road{};
    std::uint16_t surface{};
    friend bool operator==(const Terrain&, const Terrain&) = default;
};

struct Placement {
    std::uint32_t id{};
    Actor kind{};
    Cell cell{};
    friend bool operator==(const Placement&, const Placement&) = default;
};

struct Wave {
    int at_tick{}; // -1 waits for explicit activation by a mission trigger.
    Actor kind{Actor::raider};
    Cell entry{};
    std::uint32_t id{}; // Durable actor ID. Zero belongs to a legacy schedule.
    friend bool operator==(const Wave&, const Wave&) = default;
};

struct Project {
    std::string title{"Brinehook"};
    int width{32};
    int height{24};
    int deadline_ticks{9 * 60 * ticks_per_second};
    int charge_ticks{5 * 60 * ticks_per_second};
    int transfer_ticks{5 * ticks_per_second};
    int flood_ticks{20 * ticks_per_second};
    int drain_ticks{10 * ticks_per_second};
    std::uint8_t initial_feeds{charge_and_pump};
    std::array<ActorStats, actor_count> actor_stats{default_profiles()};
    std::vector<Terrain> terrain;
    std::vector<Placement> placements;
    std::vector<Wave> waves;
    ObjectiveMode objective{ObjectiveMode::evacuation};
    std::uint32_t id_high_water{}; // Retain deleted actor IDs across authoring sessions.
    std::optional<MissionDocument> mission;
    std::optional<rts::Definition> skirmish;
    std::optional<realm::Scene> scene;

    bool contains(Cell p) const noexcept {
        return p.x >= 0 && p.x < width && p.y >= 0 && p.y < height;
    }
    std::size_t index(Cell p) const noexcept {
        return static_cast<std::size_t>(p.y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(p.x);
    }
    const ActorStats& stats(Actor kind) const noexcept {
        return actor_stats[static_cast<std::size_t>(kind)];
    }
    friend bool operator==(const Project&, const Project&) = default;
};

// Legacy actors were allocated after the last placement, in stable time
// order. Resolve that identity from the source index without editing the map.
inline std::uint32_t wave_id(const Project& project, std::size_t source_index) noexcept {
    if (source_index >= project.waves.size()) return 0;
    const auto& wave = project.waves[source_index];
    if (wave.id) return wave.id;
    std::uint32_t last = 0;
    for (const auto& placement : project.placements)
        if (placement.id > last) last = placement.id;
    for (std::size_t i = 0; i < project.waves.size(); ++i) {
        const auto tick = project.waves[i].at_tick;
        if (tick < wave.at_tick || (tick == wave.at_tick && i < source_index)) ++last;
    }
    return last + 1;
}

struct Unit {
    std::uint32_t id{};
    Actor kind{};
    Cell cell{};
    int x256{};
    int y256{};
    int hp{100};
    int max_hp{100};
    int facing{};
    bool stalled{};
};

// Stable save and network codes. Outside evacuation, departed means victory,
// not_charged means elimination timed out and destroyed means the squad fell.
// A campaign's authored rules take precedence over the built-in outcomes.
enum class Outcome { playing, departed, not_charged, destroyed };
enum class EventKind {
    transfer_started, transfer_ended, flooded, drained, wave, shot, destroyed, outcome,
    mission_trigger, mission_objective, mission_message, mission_route_finished
};
struct Event {
    int tick{};
    EventKind kind{};
    Cell cell{};
    std::uint32_t actor{};
};

struct Snapshot {
    int tick{};
    int charge{};
    std::uint8_t feeds{};
    std::uint8_t target_feeds{};
    int transfer_remaining{};
    bool flooded{};
    int road_remaining{};
    Outcome outcome{Outcome::playing};
    std::vector<Unit> units;
    std::vector<Event> events; // events from the last completed step
    std::optional<MissionState> mission;
};

} // namespace sy
