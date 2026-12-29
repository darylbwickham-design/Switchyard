#include "mission_playtest.hpp"

#include "sim.hpp"

#include <algorithm>
#include <iomanip>
#include <istream>
#include <ostream>
#include <sstream>

namespace sy {
namespace {

bool fail(std::string& error, std::string message) {
    error = std::move(message);
    return false;
}

bool read_orders(std::istream& in, std::vector<RecordedOrder>& orders, int& limit, std::string& error) {
    std::string header, word;
    int version{};
    if (!(in >> header >> version >> word >> limit) || header != "SWITCHYARD-MISSION-TEST" || version != 1 ||
        word != "until" || limit < 1 || limit > 24'000)
        return fail(error, "Expected a mission test v1 and a limit of 1 to 24000 ticks.");
    std::string line;
    std::getline(in, line);
    if (line.find_first_not_of(" \r\t") != std::string::npos) return fail(error, "Unexpected text after the tick limit.");
    int previous = 0, line_number = 2;
    while (std::getline(in, line)) {
        ++line_number;
        if (line.size() > 240 || orders.size() >= 4096) return fail(error, "Mission orders exceed the test limit.");
        const auto first = line.find_first_not_of(" \r\t");
        if (first == std::string::npos || line[first] == '#') continue;
        const auto invalid = [&] { return fail(error, "Invalid mission test order on line " + std::to_string(line_number) + "."); };
        std::istringstream row(line);
        RecordedOrder order;
        std::int64_t actor{}, target{};
        if (!(row >> word >> order.tick >> actor) || order.tick < previous || order.tick >= limit ||
            actor < 1 || actor > max_actor_id) return invalid();
        order.actor = static_cast<std::uint32_t>(actor);
        if (word == "move") {
            order.type = OrderType::move;
            if (!(row >> order.destination.x >> order.destination.y)) return invalid();
        } else if (word == "attack" || word == "repair") {
            order.type = word == "attack" ? OrderType::attack : OrderType::repair;
            if (!(row >> target) || target < 1 || target > max_actor_id) return invalid();
            order.target = static_cast<std::uint32_t>(target);
        } else if (word == "stop") {
            order.type = OrderType::stop;
        } else {
            return invalid();
        }
        if (row >> word) return invalid();
        orders.push_back(order);
        previous = order.tick;
    }
    return in.eof() || fail(error, "Could not read the mission orders.");
}

const char* outcome_code(Outcome outcome) {
    switch (outcome) {
    case Outcome::departed: return "win";
    case Outcome::destroyed: return "loss";
    case Outcome::not_charged: return "timeout";
    case Outcome::playing: return "playing";
    }
    return "unknown";
}

const char* objective_code(MissionObjectiveStatus status) {
    constexpr const char* names[]{"hidden", "active", "complete", "failed"};
    return names[static_cast<std::size_t>(status)];
}

} // namespace

bool run_mission_playtest(Session& game, std::istream& source, std::ostream& report, std::string& error) {
    error.clear();
    const auto& project = game.project();
    if (!project.mission || !game.snapshot().mission || game.snapshot().tick != 0)
        return fail(error, "Open a visual mission from its beginning.");
    const auto& doc = *project.mission;
    std::vector<RecordedOrder> orders;
    int limit{};
    if (!read_orders(source, orders, limit, error)) return false;
    auto next = orders.begin();
    auto last_blocked = game.snapshot().mission->blocked;
    report << "mission " << std::quoted(project.title) << '\n';
    while (game.snapshot().outcome == Outcome::playing && game.snapshot().tick < limit) {
        while (next != orders.end() && next->tick == game.snapshot().tick) {
            if (!game.apply(*next))
                return fail(error, "Rejected order for actor #" + std::to_string(next->actor) + " at tick " + std::to_string(next->tick) + ".");
            ++next;
        }
        game.step();
        const auto& frame = game.snapshot();
        for (const auto& event : frame.events) {
            switch (event.kind) {
            case EventKind::mission_trigger: {
                const auto trigger = std::ranges::find(doc.triggers, event.actor, &MissionTrigger::id);
                report << "tick=" << event.tick << " trigger=" << event.actor << ' ' << std::quoted(trigger->name) << '\n';
                break;
            }
            case EventKind::mission_objective: {
                const auto objective = std::ranges::find(doc.objectives, event.actor, &MissionObjective::id);
                const auto index = static_cast<std::size_t>(objective - doc.objectives.begin());
                report << "tick=" << event.tick << " objective=" << event.actor <<
                    " state=" << objective_code(frame.mission->objectives[index]) << ' ' << std::quoted(objective->title) << '\n';
                break;
            }
            case EventKind::wave:
            case EventKind::destroyed:
                report << "tick=" << event.tick << (event.kind == EventKind::wave ? " reinforcement=" : " destroyed=") <<
                    event.actor << " cell=" << event.cell.x << ',' << event.cell.y << '\n';
                break;
            case EventKind::mission_route_finished:
                report << "tick=" << event.tick << " route_finished=" << event.actor <<
                    " endpoint=" << event.cell.x << ',' << event.cell.y << '\n';
                break;
            default: break;
            }
        }
        const auto& mission = *frame.mission;
        for (std::size_t i = 0; i < last_blocked.size(); ++i) {
            if (mission.blocked[i] != last_blocked[i])
                report << "tick=" << frame.tick << " region=" << doc.regions[i].id <<
                    (mission.blocked[i] ? " blocked\n" : " opened\n");
        }
        last_blocked = mission.blocked;
        if (mission.message_tick == frame.tick) {
            if (const auto* message = current_mission_message(doc, mission))
                report << "tick=" << frame.tick << " message=" << std::quoted(message->text) << '\n';
        }
    }
    const auto& end = game.snapshot();
    for (std::size_t i = 0; i < doc.objectives.size(); ++i) {
        report << "objective=" << doc.objectives[i].id << " final=" << objective_code(end.mission->objectives[i]) << '\n';
    }
    report << "tick=" << end.tick << " outcome=" << outcome_code(end.outcome) << " checksum=" << game.state_checksum() << '\n';
    return report.good() || fail(error, "Could not write the mission report.");
}

} // namespace sy
