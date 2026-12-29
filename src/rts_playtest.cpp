#include "rts_playtest.hpp"
#include "model.hpp"
#include "group_orders.hpp"

#include <iomanip>
#include <sstream>
#include <string_view>

namespace sy::rts {
namespace {
struct Instruction {
    int tick{};
    Order order;
    bool fighters{};
};

bool parse(std::istringstream& line, Instruction& instruction) {
    std::string word;
    if (!(line >> word >> instruction.tick)) return false;
    auto& order = instruction.order;
    if (word == "build") {
        order.command = Command::build;
        line >> order.target >> order.cell.x >> order.cell.y;
    } else if (word == "train" || word == "attack") {
        order.command = word == "train" ? Command::train : Command::attack;
        line >> order.actor >> order.target;
        instruction.fighters = !order.actor && order.command == Command::attack;
    } else if (word == "move" || word == "harvest") {
        order.command = word == "move" ? Command::move : Command::harvest;
        line >> order.actor >> order.cell.x >> order.cell.y;
        instruction.fighters = !order.actor && order.command == Command::move;
    } else if (word == "stop" || word == "cancel") {
        order.command = word == "cancel" ? Command::cancel : Command::stop;
        line >> order.actor;
    } else return false;
    return line && !(line >> word);
}

void print_state(std::ostream& out, const World& game) {
    const auto& state = game.state();
    out << "tick=" << state.tick;
    for (int side : {human, computer}) {
        const auto& e = state.sides[side];
        out << (side == human ? " player" : " rival") << " credits=" << e.credits
            << " harvested=" << e.harvested << " trained=" << e.produced << " built=" << e.built
            << " power=" << e.supply - e.demand;
    }
    out << " checksum=" << game.checksum() << '\n';
}
} // namespace

bool run_trial(const Project& project, std::istream& orders, std::ostream& report, std::string& error) {
    const auto fail = [&](std::string why) { error = std::move(why); return false; };
    if (!project.skirmish) return fail("Select a skirmish map.");
    std::string header, word, line;
    int version{}, limit{};
    if (!(orders >> header >> version >> word >> limit) || header != "SWITCHYARD-SKIRMISH-TEST" ||
        version != 1 || word != "until" || limit < 1 || limit > 24000)
        return fail("Expected SWITCHYARD-SKIRMISH-TEST 1 and a limit of 1 to 24000 ticks.");
    std::getline(orders, line);
    if (line.find_first_not_of(" \t\r") != line.npos) return fail("Extra characters after tick limit.");
    std::vector<Instruction> program;
    int row = 2;
    while (std::getline(orders, line)) {
        ++row;
        const auto pos = line.find_first_not_of(" \r\t");
        if (pos == line.npos || line[pos] == '#') continue;
        Instruction item;
        std::istringstream input(line);
        if (line.size() > 240 || program.size() >= 4096 || !parse(input, item) ||
            item.tick < (program.empty() ? 0 : program.back().tick) || item.tick >= limit)
            return fail("Invalid skirmish order at line " + std::to_string(row) + ".");
        program.push_back(item);
    }
    if (!orders.eof()) return fail("Skirmish order read failed.");
    World game(project, *project.skirmish);
    const auto& state = game.state();
    report << "skirmish " << std::quoted(project.title) << '\n';
    auto next = program.begin();
    print_state(report, game);
    while (state.result == Result::playing && state.tick < limit) {
        while (next != program.end() && next->tick == state.tick) {
            auto order = next->order;
            std::string reason;
            bool accepted = false;
            if (next->fighters) {
                std::vector<Id> fighters;
                for (const auto& unit : state.entities) {
                    if (unit.side != human || find_type(*project.skirmish, unit.type)->role != Role::fighter) continue;
                    fighters.push_back(unit.id);
                    if (fighters.size() == max_control_group) break;
                }
                if (order.command == Command::move) {
                    for (const auto& move : plan_skirmish_move(project, *project.skirmish, state, fighters, order.cell))
                        if (game.issue(human, {Command::move, move.actor, move.destination}, reason)) accepted = true;
                } else {
                    for (auto id : fighters) {
                        order.actor = id;
                        if (game.issue(human, order, reason)) accepted = true;
                    }
                }
            } else accepted = game.issue(human, order, reason);
            if (!accepted) return fail("Order rejected at tick " + std::to_string(state.tick) + ". " + reason);
            ++next;
        }
        game.step();
        if (state.tick % 200 == 0 || state.tick == limit || state.result != Result::playing)
            print_state(report, game);
    }
    constexpr std::array outcomes{"playing","win","loss","draw"};
    report << "tick=" << state.tick << " outcome=" << outcomes.at(unsigned(state.result))
           << " checksum=" << game.checksum() << '\n';
    return report.good() || fail("Cannot write skirmish trace.");
}
} // namespace sy::rts
