#include "rule_plugin_host.hpp"

#include <array>
#include <iostream>
#include <stdexcept>

namespace {
using namespace sy::rules;
constexpr std::string_view every = "sample.interval.every";
constexpr std::string_view gated = "sample.interval.gated";

void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

void rejected(const sy::RulePluginHost& host, std::string_view id, std::span<const int> args,
              const State& state) {
    try {
        host.evaluate(id, args, state);
    } catch (const std::invalid_argument& error) {
        check(std::string_view(error.what()).find(id) != std::string_view::npos, "Missing error context.");
        return;
    }
    throw std::runtime_error("A bad predicate call returned a valid decision.");
}

constexpr auto program = R"(SWITCHYARD-RULES 1
player 1
signal 2 1
counter 7 49 100
rule 1 10 0 1 "Dispatch pulse"
  when external sample.interval.every 20 3
  do add 7 1
end
rule 2 20 0 0 "Release the gate"
  when external sample.interval.gated 2 7 50
  do finish 1
end
)";

void engine_checks(const sy::RulePluginHost& host) {
    const ExternalPredicate evaluate = [&](std::string_view id, std::span<const int> args, const State& s) {
        return host.evaluate(id, args, s);
    };
    const auto scenario = parse(program);
    Engine first(scenario, evaluate), second(parse(serialize(scenario)), evaluate);
    for (int tick = 1; tick <= 3; ++tick) {
        first.step();
        second.step();
        check(first.state() == second.state(), "Decisions changed after serializing the rules.");
        check(first.state().completion.has_value() == (tick == 3), "Wrong trigger tick.");
    }
    check(first.state().counters.at(CounterId{7}) == 50, "The gate missed the earlier action.");

    // The first action modifies the tentative counter at tick 3. The second
    // predicate only runs then and rejects a missing counter. Neither the
    // action, nor the input or rule clock, may survive the failed step.
    auto invalid = scenario;
    invalid.milestones[1].all = {Clock{Compare::at_least, 3}, External{std::string(gated), {2, 99, 50}}};
    Engine broken(invalid, evaluate);
    broken.step();
    broken.step();
    const auto previous = broken.state();
    Inputs input;
    input.signals[SignalId{2}] = false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        bool failed = false;
        try {
            broken.step(input);
        } catch (const std::runtime_error& e) {
            std::string_view detail(e.what());
            failed = detail.find(gated) != detail.npos && detail.find("tick 3") != detail.npos;
        }
        check(failed && broken.state() == previous, "A failed native predicate committed a partial tick.");
    }
}
} // namespace

int wmain(int argc, wchar_t** argv) try {
    check(argc == 2 || argc == 3, "Pass interval_rule.dll and optionally yard_report.dll.");
    sy::RulePluginHost host;
    std::string error;
    if (argc == 3) check(!host.load(argv[2], error) && host.predicates().empty(),
                         "Registered an editor DLL as a gameplay plugin.");
    check(host.load(argv[1], error), error);
    check(!host.load(argv[1], error), "Duplicate module accepted.");
    check(host.predicates() == std::vector<std::string>{std::string(every), std::string(gated)},
          "Unexpected predicate registrations.");
    State state;
    state.counters[CounterId{7}] = 50;
    state.signals[SignalId{2}] = true;
    for (int tick = 0; tick < 100; ++tick) {
        state.tick = tick;
        for (int repeat = 0; repeat < 2; ++repeat)
            check(host.evaluate(every, std::array{20, 3}, state) == (tick % 20 == 3), "Bad interval.");
    }
    check(host.evaluate(gated, std::array{2, 7, 50}, state), "Threshold equality failed.");
    check(host.evaluate(gated, std::array{2, 7, -5}, state), "Lost a signed argument.");
    state.signals[SignalId{2}] = false;
    check(!host.evaluate(gated, std::array{2, 7, 0}, state), "Disabled signal passed.");
    rejected(host, "unknown.predicate", {}, state);
    rejected(host, every, std::array{1}, state);
    rejected(host, every, std::array<int, 9>{}, state);
    rejected(host, every, std::array{0, 0}, state);
    rejected(host, gated, std::array{8, 7, 50}, state);
    engine_checks(host);
    host.clear();
    check(host.predicates().empty(), "Unloaded predicate still registered.");
    rejected(host, every, std::array{20, 3}, state);
    check(host.load(argv[1], error), error);
    engine_checks(host);
    std::cout << "Native rules passed repeatability, read-only lookups, rollback and reload checks.\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "Rule plugin test failed. " << e.what() << '\n';
    return 1;
}
