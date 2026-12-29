#include "rules.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <type_traits>

namespace {

using namespace sy::rules;
static_assert(!std::is_convertible_v<RegionId, PlayerId>);
static_assert(!std::is_convertible_v<CounterId, SignalId>);

constexpr PlayerId amber{1}, blue{2};
constexpr RegionId road{1};
constexpr CounterId score_a{1}, score_b{2};
constexpr SignalId charger{1}, pump{2};

void check(bool pass, const char* reason) {
    if (!pass) throw std::runtime_error(reason);
}

template<class F> void invalid(F action) {
    try { action(); }
    catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("Expected validation to reject a bad rule or input");
}

void until(Engine& engine, int tick, const Inputs& input = {}) {
    while (!engine.state().completion && engine.state().tick < tick) engine.step(input);
    check(engine.state().tick == tick, "unexpected completion time");
}

Inputs signal(SignalId id, bool value) {
    Inputs in;
    in.signals.emplace(id, value);
    return in;
}

void pumps() {
    auto source = parse(examples::extraction());
    Engine game(source);
    until(game, 1200);
    game.step(signal(pump, false));
    until(game, 1599);
    check(game.state().blocked.empty() && game.state().progress.at({2}).held == 399,
          "flood fired early");
    const auto events = game.step();
    check(events.size() == 2 && events.back().tick == 1600 && events.back().source == MilestoneId{2}
          && std::get<SetBlocked>(events.back().action).value && game.state().blocked.contains(road),
          "missing exact 80-second flood event");
    until(game, 1900);
    game.step(signal(pump, true));
    until(game, 2099);
    check(game.state().blocked.contains(road), "drain fired early");
    game.step();
    check(game.state().blocked.empty(), "expected a dry road at 105 seconds");
    game.step(signal(pump, false));
    until(game, 2488);
    game.step(signal(pump, true));
    check(game.state().progress.at({2}).held == 0, "interruption must reset delay");
    game.step(signal(pump, false));
    until(game, 2888);
    check(game.state().blocked.empty(), "interrupted flood resumed instead of restarting");
    game.step();
    check(game.state().blocked.contains(road), "road failed to reflood");
    until(game, 10800);
    check(game.state().completion == Completion{amber, {5}, 10800} &&
          game.state().counters.at(score_a) == 6000, "charged extraction outcome");
    auto frozen = game.state();
    check(game.step().empty() && game.state() == frozen, "terminal state is not frozen");

    // The designer changes only the authored delay. Reopen and replay.
    source.milestones[1].delay = 240;
    Engine faster(parse(serialize(source)));
    until(faster, 1200);
    faster.step(signal(pump, false));
    until(faster, 1439);
    check(faster.state().blocked.empty(), "edited delay fired early");
    faster.step();
    check(faster.state().blocked.contains(road), "edited flood should occur at 72 seconds");
}

void deadline() {
    Engine game(parse(examples::extraction()));
    game.step(signal(charger, false));
    until(game, 4800);
    auto missed = game;
    game.step(signal(charger, true));
    until(game, 10799);
    check(game.state().counters.at(score_a) == 5999, "incorrect charge just before deadline");
    auto destroyed = game;
    Inputs damage;
    damage.destroyed.insert({1});
    destroyed.step(damage);
    game.step();
    check(destroyed.state().completion == Completion{blue, {4}, 10800},
          "destruction outranks a full battery");
    check(game.state().completion == Completion{amber, {5}, 10800},
          "final charge increment counts toward departure");
    until(missed, 10800);
    check(missed.state().completion == Completion{blue, {6}, 10800}, "missed departure");
}

void territory() {
    const auto program = parse(examples::territory());
    Engine game(program);
    Inputs a, b, contested;
    a.occupancy[{road, amber}] = 4;
    b.occupancy[{road, blue}] = 1;
    contested = a;
    contested.occupancy[{road, blue}] = 1;
    until(game, 59, a);
    check(game.state().owners.at(road) == PlayerId{}, "early capture");
    game.step(contested);
    check(!game.state().progress.at({1}).held, "contested capture should reset");
    until(game, 120, a);
    check(game.state().owners.at(road) == amber && game.state().counters.at(score_a) == 1,
          "capture did not feed scoring");
    until(game, 139, a);
    check(game.state().counters.at(score_a) == 1, "ignored scoring cooldown");
    game.step(a);
    check(game.state().counters.at(score_a) == 2, "missed second point");
    until(game, 200, contested);
    check(game.state().counters.at(score_a) == 2, "contested territory scored");
    until(game, 260, b);
    check(game.state().owners.at(road) == blue, "capture transfer");
    until(game, 340, b);
    check(game.state().completion == Completion{blue, {6}, 340} &&
          game.state().counters.at(score_b) == 5, "blue final score");
    Engine fast(program);
    until(fast, 140, a);
    check(fast.state().completion == Completion{amber, {5}, 140}, "amber final score");
    Engine neutral(program);
    until(neutral, 1800);
    check(neutral.state().completion == Completion{PlayerId{}, {7}, 1800}, "timed draw");
}

void ordering() {
    // The authoring order deliberately differs from execution order.
    auto source = parse(R"(SWITCHYARD-RULES 1
player 1
player 2
region 1
signal 1 0
counter 1 0 5
rule 3 20 0 0 "Blue loses tie"
  if signal 1 1
  do finish 2
end
rule 2 20 0 0 "Amber wins tie"
  if signal 1 1
  if counter 1 eq 0
  do finish 1
end
rule 1 10 2 0 "Raise flag"
  if owner 1 1 1
  do set 1 4
  do add 1 -7
  do signal 1 1
end
)");
    const auto canonical = serialize(source);
    std::reverse(source.milestones.begin(), source.milestones.end());
    check(serialize(source) == canonical && serialize(parse(canonical)) == canonical,
          "canonical rule serialization mismatch");
    Engine first(source), second(parse(canonical));
    Inputs input;
    input.owners[road] = amber;
    first.step(input);
    second.step(input);
    const auto effects = first.step();
    second.step();
    check(effects.size() == 4 && first.state().completion == Completion{amber, {2}, 2},
          "deterministic tie or action ordering");
    check(first.state() == second.state(), "state mismatch after authoring round trip");

    auto multiplayer = parse(examples::territory());
    multiplayer.players.insert({3});
    multiplayer.milestones.push_back({{30}, 1, 4, 0, "Third faction escaped",
        {Occupancy{road, {3}, Compare::at_least, 2}}, {Finish{{3}}}});
    Engine third(parse(serialize(multiplayer)));
    Inputs squad;
    squad.occupancy[{road, {3}}] = 2;
    until(third, 4, squad);
    check(third.state().completion == Completion{{3}, {30}, 4}, "third player cannot win");
}

void validation() {
    invalid([] { parse("SWITCHYARD-RULES 2"); });
    invalid([] { parse("SWITCHYARD-RULES 1\nplayer 1\nplayer 1"); });
    invalid([] { parse("SWITCHYARD-RULES 1\nplayer 1\nrule 1 0 0 1 \"missing end\""); });
    invalid([] { parse("SWITCHYARD-RULES 1\nsignal 1 2"); });
    invalid([] { parse(std::string(1024 * 1024 + 1, ' ')); });
    auto bad = parse(examples::extraction());
    bad.entities.clear();
    invalid([&] { Engine engine(bad); });
    bad = parse(examples::territory());
    bad.milestones[0].delay = -1;
    invalid([&] { serialize(bad); });
    bad = parse(examples::territory());
    bad.milestones[1].id = bad.milestones[0].id;
    invalid([&] { Engine engine(bad); });
    bad = parse(examples::territory());
    bad.milestones.back().actions.push_back(Claim{road, blue});
    invalid([&] { Engine engine(bad); });
    Engine game(parse(examples::extraction()));
    auto input = signal(pump, false);
    input.occupancy[{road, {99}}] = 1;
    const auto old = game.state();
    invalid([&] { game.step(input); });
    check(old == game.state(), "invalid input partially mutated state");
}

void external_source() {
    const auto source = [](const std::string& expression) {
        return "SWITCHYARD-RULES 1\nplayer 1\nrule 1 1 0 0 \"Test\"\n  " +
               expression + "\n  do finish 1\nend\n";
    };
    const auto args = "studio.clock.every -2147483648 -10 -1 0 7 90 12345 2147483647";
    auto p = parse(source(std::string("if external ") + args));
    const auto canonical = serialize(p);
    check(canonical == source(std::string("when external ") + args),
          "canonical external form lost integer values");
    check(serialize(parse(canonical)) == canonical, "external source did not round-trip");
    invalid([&] { Engine engine(p); });
    Engine engine(p, [](std::string_view id, std::span<const int> values, const State& state) {
        return id == "studio.clock.every" && values.size() == 8 && values[0] == (-2147483647 - 1) &&
               values[7] == 2147483647 && state.tick == 1;
    });
    engine.step();
    check(engine.state().completion == Completion{amber, {1}, 1}, "argument range or order changed");
    for (auto bad : {"plain", ".missing", "trailing.", "a..b", "a:b", "a/b", "a.B",
                     "a.b 1 2 3 4 5 6 7 8 9", "a.b 0.5", "a.b -2147483649", "a.b 2147483648",
                     "a.b 1-2", "a.b text", "a.b 0x2", "a.b +"}) {
        invalid([&] { parse(source(std::string("when external ") + bad)); });
    }
    parse(source("when external a." + std::string(86, 'x')));
    invalid([&] { parse(source("when external a." + std::string(87, 'x'))); });
    auto& custom = std::get<External>(p.milestones.front().all.front());
    custom.args.push_back(9);
    invalid([&] { serialize(p); });
    custom = External{"broken", {}};
    invalid([&] { Engine e(p, [](auto, auto, const auto&) { return true; }); });
}

void external_queries() {
    const auto program = parse(R"(SWITCHYARD-RULES 1
player 1
signal 1 0
counter 1 0 10
entity 4
region 1
rule 1 10 0 1 "Count"
  if clock ge 1
  do add 1 1
end
rule 2 15 0 0 "Lock"
  if signal 1 1
  do block 1 1
end
rule 3 20 0 0 "Provider"
  if signal 1 1
  when external sample.interval.gated 1 1 2
  when external host.ready
  do finish 1
end
)");
    int contacts = 0;
    const ExternalPredicate third_party = [&](std::string_view id, std::span<const int> args,
                                              const State& state) {
        ++contacts;
        if (id != "sample.interval.gated") throw std::invalid_argument("Unknown predicate");
        if (args.size() != 3) throw std::invalid_argument("Expected three arguments");
        return state.signals.at({static_cast<std::uint32_t>(args[0])}) &&
               state.counters.at({static_cast<std::uint32_t>(args[1])}) >= args[2];
    };
    const ExternalPredicate host = [&](std::string_view id, std::span<const int> args,
                                        const State& state) {
        if (id == "host.ready") {
            if (!state.owners.at(road).value) throw std::invalid_argument("Missing owner");
            return args.empty() && state.destroyed.contains({4}) && state.blocked.contains(road);
        }
        return third_party(id, args, state);
    };
    Engine guarded(program, host);
    guarded.step();
    check(!contacts, "unreachable predicate was invoked");
    const auto before = guarded.state();
    auto input = signal(charger, true);
    input.destroyed.insert({4});
    std::string message;
    try { guarded.step(input); }
    catch (const std::runtime_error& e) { message = e.what(); }
    check(message.find("Rule 3") != message.npos && message.find("tick 2") != message.npos &&
          message.find("host.ready") != message.npos && message.find("Missing owner") != message.npos,
          "incomplete external diagnostic");
    check(before == guarded.state(), "rejected predicate committed an earlier action or input");
    input.owners[road] = amber;
    auto effects = guarded.step(input);
    check(effects.size() == 3 && guarded.state().completion == Completion{amber, {3}, 2} &&
          guarded.state().counters.at(score_a) == 2, "retry failed to commit exactly once");
    Engine replay(parse(serialize(program)), host);
    replay.step();
    replay.step(input);
    check(replay.state() == guarded.state(), "retry differs from uninterrupted run");
    Engine unknown(program, third_party);
    unknown.step(input); // count = 1, external false. Later unknown ID must be skipped.
    const auto once = unknown.state();
    check(once.tick == 1 && !once.completion, "false predicate mistaken for an evaluation error");
    message.clear();
    try { unknown.step(); }
    catch (const std::runtime_error& e) { message = e.what(); }
    check(message.find("Unknown predicate") != message.npos && unknown.state() == once,
          "unknown predicate failed to roll back the interval");
}

} // namespace

int main() {
    try {
        pumps();
        deadline();
        territory();
        ordering();
        validation();
        external_source();
        external_queries();
        std::cout << "Rule tests passed. Flood 1600, drain 2100, edited flood 1440, "
                     "extraction 10800, relay recapture win 340.\n";
    } catch (const std::exception& error) {
        std::cerr << "Rule tests failed. " << error.what() << '\n';
        return 1;
    }
}
