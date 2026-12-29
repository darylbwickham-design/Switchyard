#include "mission_document.hpp"

#include "model.hpp"

#include <algorithm>
#include <array>
#include <iomanip>
#include <locale>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace sy {
namespace {

using namespace std::literals;
constexpr std::array checks{"start"sv, "time"sv, "allies"sv, "enemies"sv, "clear"sv,
                            "destroyed"sv, "complete"sv, "failed"sv, "required"sv, "route_complete"sv};
constexpr std::array actions{"show"sv, "complete"sv, "fail"sv, "block"sv, "open"sv,
                             "reinforce"sv, "message"sv, "victory"sv, "defeat"sv, "assign_route"sv, "stop_squad"sv};
constexpr int max_tick = 86400 * ticks_per_second;

void require(bool condition, std::string message) {
    if (!condition) throw std::invalid_argument(std::move(message));
}

bool good_text(std::string_view text, std::size_t limit, bool name = false) {
    if (text.size() > limit || (name && text.find_first_not_of(' ') == text.npos)) return false;
    for (std::size_t i = 0; i < text.size();) {
        const auto first = static_cast<unsigned char>(text[i++]);
        if (first < 128) {
            if (first == 127 || (first < 32 && (name || (first != '\n' && first != '\r' && first != '\t'))))
                return false;
            continue;
        }
        const int tails = first < 0xc2 ? -1 : first < 0xe0 ? 1 : first < 0xf0 ? 2 : first <= 0xf4 ? 3 : -1;
        if (tails == -1 || text.size() - i < static_cast<std::size_t>(tails)) return false;
        const auto next = static_cast<unsigned char>(text[i]);
        if ((first == 0xe0 && next < 0xa0) || (first == 0xed && next >= 0xa0) ||
            (first == 0xf0 && next < 0x90) || (first == 0xf4 && next >= 0x90)) return false;
        for (int tail = 0; tail < tails; ++tail)
            if ((static_cast<unsigned char>(text[i++]) & 0xc0) != 0x80) return false;
    }
    return true;
}

template<class Entries>
void check_ids(const Entries& entries, std::string_view label) {
    std::set<std::uint32_t> ids;
    for (const auto& entry : entries)
        require(entry.id && entry.id <= 1'000'000'000u && ids.insert(entry.id).second,
                "Choose a unique positive ID for each mission " + std::string(label) + ".");
}

template<class Entries>
auto find_by_id(const Entries& entries, std::uint32_t id) {
    using Entry = typename Entries::value_type;
    return std::ranges::find(entries, id, &Entry::id);
}

template<class Entries>
std::size_t index_of(const Entries& entries, std::uint32_t id) {
    return static_cast<std::size_t>(find_by_id(entries, id) - entries.begin());
}

void check_document(const Project& project, const MissionDocument& m) {
    require(m.regions.size() <= mission_max_regions && m.objectives.size() <= mission_max_objectives &&
            m.triggers.size() <= mission_max_triggers, "The mission exceeds its region, objective or trigger capacity.");
    require(m.squads.size() <= mission_max_squads && m.routes.size() <= mission_max_routes,
            "Use up to 32 squads and 32 routes per mission.");
    require(good_text(m.briefing, mission_max_text), "The mission briefing must be valid UTF-8 up to 500 bytes.");
    check_ids(m.regions, "region");
    check_ids(m.objectives, "objective");
    check_ids(m.triggers, "trigger");
    check_ids(m.squads, "squad");
    check_ids(m.routes, "route");
    for (const auto& region : m.regions) {
        require(good_text(region.name, mission_max_name, true), "Name each mission region.");
        require(project.contains(region.from) && project.contains(region.to) &&
                region.from.x <= region.to.x && region.from.y <= region.to.y,
                "Move region '" + region.name + "' inside the map.");
    }
    for (const auto& objective : m.objectives) {
        require(good_text(objective.title, mission_max_name, true), "Give each objective a title up to 80 UTF-8 bytes.");
        require(good_text(objective.description, mission_max_text), "Keep each objective description within 500 UTF-8 bytes.");
    }
    std::set<std::uint32_t> actor_ids, mobile_ids;
    const auto add_actor = [&](std::uint32_t id, Actor kind) {
        actor_ids.insert(id);
        if (!m.squads.empty() && default_actor_stats(kind).speed) mobile_ids.insert(id);
    };
    for (const auto& item : project.placements) add_actor(item.id, item.kind);
    for (std::size_t i = 0; i < project.waves.size(); ++i) add_actor(wave_id(project, i), project.waves[i].kind);
    for (const auto& squad : m.squads) {
        require(good_text(squad.name, mission_max_name, true), "Name each mission squad.");
        const auto prefix = "Squad '" + squad.name + "' ";
        require(!squad.members.empty() && squad.members.size() <= mission_max_squad_members,
                prefix + "needs 1 to 32 mobile actors.");
        std::set<std::uint32_t> seen;
        for (const auto id : squad.members) {
            require(id && mobile_ids.contains(id), prefix + "needs a mobile unit or reinforcement at ID " +
                    std::to_string(id) + ".");
            require(seen.insert(id).second, prefix + "lists actor " + std::to_string(id) + " more than once.");
        }
    }
    for (const auto& route : m.routes) {
        require(good_text(route.name, mission_max_name, true), "Name each mission route.");
        const auto prefix = "Route '" + route.name + "' ";
        require(!route.points.empty() && route.points.size() <= mission_max_waypoints,
                prefix + "needs 1 to 32 waypoints.");
        bool distinct = false;
        for (const auto cell : route.points) {
            require(project.contains(cell) && project.index(cell) < project.terrain.size() &&
                    project.terrain[project.index(cell)].tile != Tile::water,
                    prefix + "needs a land cell at waypoint (" + std::to_string(cell.x) + ", " +
                    std::to_string(cell.y) + ").");
            distinct |= cell != route.points.front();
        }
        require(!route.loop || distinct, prefix + "needs at least two different waypoints to loop.");
    }
    const auto region_exists = [&](std::uint32_t id) { return find_by_id(m.regions, id) != m.regions.end(); };
    const auto objective_exists = [&](std::uint32_t id) { return find_by_id(m.objectives, id) != m.objectives.end(); };
    const auto squad_exists = [&](std::uint32_t id) { return find_by_id(m.squads, id) != m.squads.end(); };
    for (const auto& trigger : m.triggers) {
        require(good_text(trigger.name, mission_max_name, true), "Name each mission trigger.");
        const auto prefix = "Trigger '" + trigger.name + "': ";
        require(trigger.hold_ticks >= 0 && trigger.hold_ticks <= max_tick, prefix + "enter a valid hold duration.");
        require(trigger.conditions.size() <= mission_max_conditions && !trigger.actions.empty() &&
                trigger.actions.size() <= mission_max_actions, prefix + "use up to 12 conditions and 1 to 16 actions.");
        const auto check = [&](const MissionCheck& condition) {
            require(condition.kind <= MissionCheckKind::squad_route_complete, prefix + "choose a supported event or condition.");
            switch (condition.kind) {
            case MissionCheckKind::allies_in_region:
            case MissionCheckKind::enemies_in_region:
            case MissionCheckKind::enemies_absent:
                require(region_exists(condition.target), prefix + "select an existing region.");
                break;
            case MissionCheckKind::unit_destroyed:
                require(condition.target && actor_ids.contains(condition.target), prefix + "select an existing actor or wave ID.");
                break;
            case MissionCheckKind::objective_complete:
            case MissionCheckKind::objective_failed:
                require(objective_exists(condition.target), prefix + "select an existing objective.");
                break;
            case MissionCheckKind::time_reached:
                require(condition.ticks >= 1 && condition.ticks <= max_tick, prefix + "enter a positive time.");
                break;
            case MissionCheckKind::squad_route_complete:
                require(squad_exists(condition.target), prefix + "select an existing squad to check its route.");
                break;
            case MissionCheckKind::start:
            case MissionCheckKind::required_complete:
                break;
            }
            require(condition.kind == MissionCheckKind::time_reached || condition.ticks == 0,
                    prefix + "the event has an unused timer value.");
            require((condition.kind != MissionCheckKind::start && condition.kind != MissionCheckKind::time_reached &&
                     condition.kind != MissionCheckKind::required_complete) || !condition.target,
                    prefix + "the event has an unused target.");
        };
        check(trigger.event);
        for (const auto& condition : trigger.conditions) check(condition);
        bool terminal = false;
        for (const auto& action : trigger.actions) {
            require(action.kind <= MissionActionKind::stop_squad, prefix + "choose a supported action.");
            require(action.kind == MissionActionKind::message || action.text.empty(), prefix + "clear unused message text.");
            require(action.kind == MissionActionKind::assign_route || !action.argument,
                    prefix + "clear the unused route ID.");
            switch (action.kind) {
            case MissionActionKind::show_objective:
            case MissionActionKind::complete_objective:
            case MissionActionKind::fail_objective:
                require(objective_exists(action.target), prefix + "select an existing objective for the action.");
                break;
            case MissionActionKind::block_region:
            case MissionActionKind::open_region:
                require(region_exists(action.target), prefix + "select an existing region for the action.");
                break;
            case MissionActionKind::spawn_wave: {
                const auto wave = find_by_id(project.waves, action.target);
                require(wave != project.waves.end() && wave->id && wave->at_tick == -1,
                        prefix + "choose a wave set to Trigger only.");
                break;
            }
            case MissionActionKind::message:
                require(!action.target && !action.text.empty() && good_text(action.text, mission_max_text),
                        prefix + "enter a message of up to 500 UTF-8 bytes.");
                break;
            case MissionActionKind::assign_route:
                require(find_by_id(m.routes, action.argument) != m.routes.end(), prefix + "select an existing route.");
                [[fallthrough]];
            case MissionActionKind::stop_squad:
                require(squad_exists(action.target), prefix + "select an existing squad.");
                break;
            case MissionActionKind::victory:
            case MissionActionKind::defeat:
                require(!action.target && !terminal, prefix + "choose at most one mission outcome.");
                terminal = true;
                break;
            }
        }
    }
}

void expect(std::istream& in, std::string_view expected) {
    std::string word;
    require(bool(in >> word) && word == expected, "Expected mission record '" + std::string(expected) + "'.");
}

int count(std::istream& in, std::string_view label, int max) {
    expect(in, label);
    int value{};
    require(bool(in >> value) && value >= 0 && value <= max, "Invalid count for mission " + std::string(label) + ".");
    return value;
}

std::uint32_t read_id(std::istream& in) {
    std::int64_t value{};
    require(bool(in >> value) && value >= 0 && value <= max_actor_id, "Invalid mission record ID.");
    return static_cast<std::uint32_t>(value);
}

template<class Kind, std::size_t N>
Kind read_kind(std::istream& in, const std::array<std::string_view, N>& codes) {
    std::string value;
    require(bool(in >> value), "Expected an event or action type.");
    const auto kind = std::ranges::find(codes, value);
    require(kind != codes.end(), "Unknown mission event or action '" + value + "'.");
    return static_cast<Kind>(kind - codes.begin());
}

MissionCheck read_check(std::istream& in, int version) {
    MissionCheck check;
    check.kind = read_kind<MissionCheckKind>(in, checks);
    require(version >= 2 || check.kind <= MissionCheckKind::required_complete,
            "Squad checks require mission format 2.");
    check.target = read_id(in);
    require(bool(in >> check.ticks), "Invalid mission event or condition arguments.");
    return check;
}

// The mission bytes are also part of save and multiplayer identities. Keep
// version 1 byte-for-byte for documents that use only the original records.
bool uses_squad_format(const MissionDocument& doc) {
    if (!doc.squads.empty() || !doc.routes.empty()) return true;
    for (const auto& trigger : doc.triggers) {
        if (trigger.event.kind == MissionCheckKind::squad_route_complete) return true;
        for (const auto& check : trigger.conditions)
            if (check.kind == MissionCheckKind::squad_route_complete) return true;
        for (const auto& action : trigger.actions)
            if (action.kind == MissionActionKind::assign_route ||
                action.kind == MissionActionKind::stop_squad || action.argument) return true;
    }
    return false;
}

void read_squads_and_routes(std::istream& in, MissionDocument& doc) {
    doc.squads.resize(static_cast<std::size_t>(count(in, "squads", mission_max_squads)));
    for (auto& squad : doc.squads) {
        expect(in, "squad");
        squad.id = read_id(in);
        require(bool(in >> std::quoted(squad.name)), "Invalid mission squad name.");
        const int members = count(in, "members", mission_max_squad_members);
        require(members > 0, "A squad needs at least one member.");
        for (int i = 0; i < members; ++i) squad.members.push_back(read_id(in));
    }
    doc.routes.resize(static_cast<std::size_t>(count(in, "routes", mission_max_routes)));
    for (auto& route : doc.routes) {
        expect(in, "route");
        route.id = read_id(in);
        int loop{};
        require(bool(in >> std::quoted(route.name) >> loop) && (loop == 0 || loop == 1),
                "Invalid mission route name or loop flag.");
        route.loop = loop != 0;
        const int points = count(in, "points", mission_max_waypoints);
        require(points > 0, "A route needs at least one waypoint.");
        route.points.resize(static_cast<std::size_t>(points));
        for (auto& point : route.points)
            require(bool(in >> point.x >> point.y), "Invalid route waypoint.");
    }
}

void write_squads_and_routes(std::ostream& out, const MissionDocument& doc) {
    out << "squads " << doc.squads.size() << '\n';
    for (const auto& s : doc.squads) {
        out << "squad " << s.id << ' ' << std::quoted(s.name) << " members " << s.members.size();
        for (auto id : s.members) out << ' ' << id;
        out << '\n';
    }
    out << "routes " << doc.routes.size() << '\n';
    for (const auto& r : doc.routes) {
        out << "route " << r.id << ' ' << std::quoted(r.name) << ' ' << r.loop << " points " << r.points.size();
        for (auto point : r.points) out << ' ' << point.x << ' ' << point.y;
        out << '\n';
    }
}

std::ostream& write_check(std::ostream& out, const MissionCheck& check) {
    return out << checks.at(static_cast<std::size_t>(check.kind)) << ' ' << check.target << ' ' << check.ticks;
}

struct Census {
    int allies{-1}, enemies{};
};

class MissionTick {
public:
    MissionTick(const MissionDocument& document, MissionState& state, Snapshot& frame)
        : document_(document), state_(state), frame_(frame) {}

    MissionUpdate run() {
        for (std::size_t i = 0; i < document_.triggers.size(); ++i) {
            if (state_.fired[i]) continue;
            const auto& trigger = document_.triggers[i];
            auto& hold = state_.held[i];
            const bool ready = check(trigger.event) && std::ranges::all_of(trigger.conditions, [&](const MissionCheck& c) {
                return check(c);
            });
            if (!ready) { hold = 0; continue; }
            if (hold < trigger.hold_ticks) ++hold;
            if (hold < trigger.hold_ticks) continue;
            state_.fired[i] = 1;
            frame_.events.push_back({frame_.tick, EventKind::mission_trigger, {}, trigger.id});
            for (std::size_t a = 0; a < trigger.actions.size(); ++a) apply(trigger, a);
            if (update_.victory.has_value()) break;
        }
        return std::move(update_);
    }

private:
    const MissionDocument& document_;
    MissionState& state_;
    Snapshot& frame_;
    MissionUpdate update_;
    std::array<Census, mission_max_regions> census_{};
    // Session executes the queued commands after trigger evaluation. An
    // earlier action this tick has already superseded its members' old orders,
    // including for checks on a second squad sharing one of those members.
    std::set<std::uint32_t> redirected_;

    bool squad_finished(std::uint32_t id) const {
        const auto squad = find_by_id(document_.squads, id);
        bool survivor = false;
        for (auto actor : squad->members) {
            const auto unit = std::ranges::lower_bound(frame_.units, actor, {}, &Unit::id);
            if (unit == frame_.units.end() || unit->id != actor) return false; // Still waiting for an arrival.
            if (unit->hp <= 0) continue;
            if (redirected_.contains(actor)) return false;
            const auto order = std::ranges::lower_bound(state_.route_orders, actor, {}, &MissionRouteOrder::actor);
            if (order == state_.route_orders.end() || order->actor != actor || !order->finished) return false;
            survivor = true;
        }
        return survivor;
    }

    const Census& census(std::uint32_t id) {
        const auto i = index_of(document_.regions, id);
        auto& counts = census_[i];
        if (counts.allies >= 0) return counts;
        counts.allies = 0;
        for (const auto& unit : frame_.units) {
            if (unit.hp <= 0 || !document_.regions[i].contains(unit.cell)) continue;
            switch (unit.kind) {
            case Actor::walker:
            case Actor::crawler:
            case Actor::scout: ++counts.allies; break;
            case Actor::raider:
            case Actor::enemy_walker: ++counts.enemies; break;
            default: break;
            }
        }
        return counts;
    }

    bool check(const MissionCheck& item) {
        switch (item.kind) {
        case MissionCheckKind::start: return true;
        case MissionCheckKind::time_reached: return frame_.tick >= item.ticks;
        case MissionCheckKind::squad_route_complete: return squad_finished(item.target);
        case MissionCheckKind::allies_in_region: return census(item.target).allies > 0;
        case MissionCheckKind::enemies_in_region: return census(item.target).enemies > 0;
        case MissionCheckKind::enemies_absent: return !census(item.target).enemies;
        case MissionCheckKind::unit_destroyed: {
            const auto unit = std::ranges::lower_bound(frame_.units, item.target, {}, &Unit::id);
            return unit != frame_.units.end() && unit->id == item.target && unit->hp <= 0;
        }
        case MissionCheckKind::objective_complete:
        case MissionCheckKind::objective_failed:
            return state_.objectives[index_of(document_.objectives, item.target)] ==
                (item.kind == MissionCheckKind::objective_complete ? MissionObjectiveStatus::complete : MissionObjectiveStatus::failed);
        case MissionCheckKind::required_complete:
            for (std::size_t i = 0; i < document_.objectives.size(); ++i)
                if (document_.objectives[i].required && state_.objectives[i] != MissionObjectiveStatus::complete) return false;
            return true;
        }
        return false;
    }

    void apply(const MissionTrigger& trigger, std::size_t position) {
        const auto& action = trigger.actions[position];
        switch (action.kind) {
        case MissionActionKind::show_objective:
        case MissionActionKind::complete_objective:
        case MissionActionKind::fail_objective: {
            auto& status = state_.objectives[index_of(document_.objectives, action.target)];
            if (status == MissionObjectiveStatus::complete || status == MissionObjectiveStatus::failed) break;
            const auto next = action.kind == MissionActionKind::show_objective ? MissionObjectiveStatus::active :
                action.kind == MissionActionKind::complete_objective ? MissionObjectiveStatus::complete : MissionObjectiveStatus::failed;
            if (next != status) {
                status = next;
                frame_.events.push_back({frame_.tick, EventKind::mission_objective, {}, action.target});
            }
            break;
        }
        case MissionActionKind::block_region:
        case MissionActionKind::open_region: {
            auto& blocked = state_.blocked[index_of(document_.regions, action.target)];
            const auto next = std::uint8_t(action.kind == MissionActionKind::block_region);
            update_.regions_changed |= next != blocked;
            blocked = next;
            break;
        }
        case MissionActionKind::spawn_wave: update_.waves.push_back(action.target); break;
        case MissionActionKind::assign_route:
        case MissionActionKind::stop_squad: {
            const auto squad = find_by_id(document_.squads, action.target);
            redirected_.insert(squad->members.begin(), squad->members.end());
            update_.route_commands.push_back({action.target, action.argument});
            break;
        }
        case MissionActionKind::message:
            state_.message_trigger = trigger.id;
            state_.message_action = static_cast<std::uint32_t>(position + 1);
            state_.message_tick = frame_.tick;
            frame_.events.push_back({frame_.tick, EventKind::mission_message, {}, trigger.id});
            break;
        case MissionActionKind::victory: update_.victory = true; break;
        case MissionActionKind::defeat: update_.victory = false; break;
        }
    }
};

} // namespace

bool validate_mission_document(const Project& project, std::string& error) {
    error.clear();
    try {
        if (project.mission) check_document(project, *project.mission);
        return true;
    } catch (const std::invalid_argument& problem) {
        error = problem.what();
        return false;
    }
}

bool read_mission_document(std::istream& in, MissionDocument& out, std::string& error) {
    error.clear();
    try {
        expect(in, "SWITCHYARD-MISSION");
        int version{};
        require(bool(in >> version) && (version == 1 || version == 2), "Unsupported mission format version.");
        MissionDocument document;
        expect(in, "briefing");
        require(bool(in >> std::quoted(document.briefing)), "Invalid mission briefing.");
        document.regions.resize(static_cast<std::size_t>(count(in, "regions", mission_max_regions)));
        for (auto& region : document.regions) {
            expect(in, "region");
            region.id = read_id(in);
            require(bool(in >> std::quoted(region.name) >> region.from.x >> region.from.y >> region.to.x >> region.to.y),
                    "Invalid mission region.");
        }
        document.objectives.resize(static_cast<std::size_t>(count(in, "objectives", mission_max_objectives)));
        for (auto& objective : document.objectives) {
            expect(in, "objective");
            objective.id = read_id(in);
            int required{}, visible{};
            require(bool(in >> required >> visible >> std::quoted(objective.title) >>
                         std::quoted(objective.description)) && (required == 0 || required == 1) && (visible == 0 || visible == 1),
                    "Invalid mission objective.");
            objective.required = required != 0;
            objective.initially_visible = visible != 0;
        }
        if (version == 2) read_squads_and_routes(in, document);
        document.triggers.resize(static_cast<std::size_t>(count(in, "triggers", mission_max_triggers)));
        for (auto& trigger : document.triggers) {
            expect(in, "trigger");
            trigger.id = read_id(in);
            require(bool(in >> trigger.hold_ticks >> std::quoted(trigger.name)), "Invalid mission trigger.");
            expect(in, "event");
            trigger.event = read_check(in, version);
            trigger.conditions.resize(static_cast<std::size_t>(count(in, "conditions", mission_max_conditions)));
            for (auto& condition : trigger.conditions) {
                expect(in, "if");
                condition = read_check(in, version);
            }
            trigger.actions.resize(static_cast<std::size_t>(count(in, "actions", mission_max_actions)));
            for (auto& action : trigger.actions) {
                expect(in, "do");
                action.kind = read_kind<MissionActionKind>(in, actions);
                require(version >= 2 || action.kind <= MissionActionKind::defeat,
                        "Squad actions require mission format 2.");
                action.target = read_id(in);
                if (version == 2) action.argument = read_id(in);
                require(bool(in >> std::quoted(action.text)), "Invalid mission action arguments.");
            }
        }
        expect(in, "endmission");
        out = std::move(document);
        return true;
    } catch (const std::invalid_argument& problem) {
        error = problem.what();
        return false;
    }
}

std::string serialize_mission_document(const MissionDocument& m) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    const bool extended = uses_squad_format(m);
    out << "SWITCHYARD-MISSION " << (extended ? 2 : 1) << "\nbriefing " << std::quoted(m.briefing)
        << "\nregions " << m.regions.size() << '\n';
    for (const auto& r : m.regions)
        out << "region " << r.id << ' ' << std::quoted(r.name) << ' ' << r.from.x << ' ' << r.from.y << ' ' << r.to.x << ' ' << r.to.y << '\n';
    out << "objectives " << m.objectives.size() << '\n';
    for (const auto& o : m.objectives)
        out << "objective " << o.id << ' ' << o.required << ' ' << o.initially_visible << ' ' << std::quoted(o.title) << ' '
            << std::quoted(o.description) << '\n';
    if (extended) write_squads_and_routes(out, m);
    out << "triggers " << m.triggers.size() << '\n';
    for (const auto& t : m.triggers) {
        out << "trigger " << t.id << ' ' << t.hold_ticks << ' ' << std::quoted(t.name) << '\n';
        write_check(out << "event ", t.event) << "\nconditions " << t.conditions.size() << '\n';
        for (const auto& check : t.conditions) write_check(out << "if ", check) << '\n';
        out << "actions " << t.actions.size() << '\n';
        for (const auto& action : t.actions) {
            out << "do " << actions.at(static_cast<std::size_t>(action.kind)) << ' ' << action.target << ' ';
            if (extended) out << action.argument << ' ';
            out << std::quoted(action.text) << '\n';
        }
    }
    out << "endmission\n";
    return out.str();
}

MissionState initial_mission_state(const MissionDocument& document) {
    MissionState state;
    state.held.resize(document.triggers.size());
    state.fired.resize(document.triggers.size());
    state.blocked.resize(document.regions.size());
    for (const auto& item : document.objectives)
        state.objectives.push_back(item.initially_visible ? MissionObjectiveStatus::active : MissionObjectiveStatus::hidden);
    return state;
}

MissionUpdate step_visual_mission(const MissionDocument& document, MissionState& state, Snapshot& frame) {
    return MissionTick(document, state, frame).run();
}

const MissionAction* current_mission_message(const MissionDocument& document, const MissionState& state) noexcept {
    const auto trigger = find_by_id(document.triggers, state.message_trigger);
    if (trigger == document.triggers.end() || !state.message_action || state.message_action > trigger->actions.size()) return nullptr;
    const auto& action = trigger->actions[state.message_action - 1];
    return action.kind == MissionActionKind::message ? &action : nullptr;
}

} // namespace sy
