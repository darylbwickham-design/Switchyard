#include "strategy.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <type_traits>

namespace {

using namespace sy::strategy;
namespace rules = sy::rules;
constexpr PlayerId west{1}, east{2};
constexpr RegionId ridge{2};
constexpr ResourceId ore{1};
static_assert(!std::is_convertible_v<PrototypeId, ResourceId>);

void check(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}

template<class F> void invalid(F action) {
    try { action(); }
    catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("Expected malformed content rejection.");
}

void send(StrategyWorld& world, Order order) {
    std::string error;
    if (!world.submit(order, error)) throw std::runtime_error(error);
}

void advance(StrategyWorld& world, int tick) {
    while (world.snapshot().tick < tick && !world.objectives().completion) {
        const auto report = world.step();
        if (!report.rejected.empty()) throw std::runtime_error(report.rejected.begin()->second);
    }
    check(world.snapshot().tick == tick, "Strategy match ended too early.");
}

void roundtrip() {
    const auto text = serialize_definition(iron_basin());
    const auto parsed = parse_definition(text);
    check(serialize_definition(parsed) == text, "Strategy source round trip.");
    invalid([&] { parse_definition("SWITCHYARD-STRATEGY 2\n"); });
    invalid([&] { parse_definition("SWITCHYARD-STRATEGY 1\nplayer 1 1 \"X\"\nplayer 1 2 \"Y\"\n"); });
    invalid([&] { parse_definition(text.substr(0, text.find("objectives"))); });
    auto bad = parsed;
    bad.prototypes.at({1}).recipes.insert({99});
    invalid([&] { StrategyWorld x(bad); });
    bad = parsed;
    bad.players.at(west).starting_stock[ore] = -1;
    invalid([&] { validate(bad); });
    bad = parsed;
    bad.version = 99;
    invalid([&] { serialize_definition(bad); });
    bad = parsed;
    bad.gates.at({1}).at_least = 900;
    invalid([&] { validate(bad); });
    bad = parsed;
    bad.prototypes.at({3}).harvest_ticks = 0;
    invalid([&] { validate(bad); });
    bad = parsed;
    bad.regions.erase(ridge);
    invalid([&] { validate(bad); });
    bad = parsed;
    bad.objectives.players.insert({99});
    invalid([&] { validate(bad); });
}

void replay() {
    StrategyWorld original(iron_basin());
    StrategyWorld reopened(parse_definition(serialize_definition(original.definition())));
    auto orders = iron_basin_orders();
    for (auto order : orders) send(original, order);
    std::reverse(orders.begin(), orders.end());
    for (auto order : orders) send(reopened, order);
    check(original.snapshot() == reopened.snapshot(), "Input ordering depends on arrival order.");
    const auto& s = original.snapshot();
    const auto stock = [&](PlayerId player) { return s.inventories.at(player).at(ore); };
    for (int tick = 1; tick <= 309; ++tick) {
        const auto a = original.step();
        const auto b = reopened.step();
        check(a.rejected.empty() && b.rejected.empty() && a.events == b.events &&
              s == reopened.snapshot() && s.tick == tick && s.objectives.tick == tick,
              "Reopened project diverged from the original.");
        if (tick == 1) check(stock(west) == 40 && stock(east) == 40, "Carrier costs.");
        if (tick == 39) check(s.assets.size() == 2, "Production completed early.");
        if (tick == 40) check(s.assets.at({3}).owner == west && s.assets.at({4}).owner == east,
                              "Birth order must follow producer ID.");
        if (tick == 80) check(stock(west) == 60 && s.nodes.at({1}).remaining == 80, "Carrier collection.");
        if (tick == 109) check(s.assets.at({3}).travel_remaining == 1, "Transit timing.");
        if (tick == 110) check(s.assets.at({3}).region == ridge, "Carrier arrival.");
        if (tick == 149) check(s.regions.at(ridge).held == 39 && !s.regions.at(ridge).owner.value,
                               "Capture completed early.");
        if (tick == 150) check(s.regions.at(ridge).owner == west, "Territory ownership.");
        if (tick == 151) check(stock(west) == 0, "Extractor cost.");
        if (tick == 210) check(s.assets.at({5}).prototype == PrototypeId{3}, "Deployed extractor.");
        if (tick == 240) check(stock(east) == 140 && s.nodes.at({3}).remaining == 0 &&
                               !s.objectives.completion, "Stock alone should not win.");
        if (tick == 290) check(stock(west) == 100 && s.objectives.signals.at({1}) &&
                               s.objectives.progress.at({4}).held == 1, "Stock gate did not open.");
    }
    check(s.objectives.completion == rules::Completion{west, {4}, 309} &&
          s.nodes.at({2}).remaining == 200, "Expected a territorial export win.");
    const auto end = s;
    original.step();
    std::string error;
    check(s == end && !original.submit(orders.front(), error), "Finished game accepted input.");
    std::ostringstream trace;
    check(run_iron_basin(trace, error) && trace.str().find("Final tick 309") != std::string::npos,
          "Reference run failed.");
    std::cout << trace.str();
}

void permissions_and_costs() {
    StrategyWorld world(iron_basin());
    std::string error;
    const Order first{{1, west, 1}, Produce{{1}, {2}}};
    send(world, first);
    check(!world.submit(first, error) && !error.empty(), "Accepted duplicate order.");
    check(!world.submit({{1, {77}, 1}, Stop{{1}}}, error), "Accepted unknown player.");
    send(world, {{1, west, 2}, Produce{{1}, {2}}});
    send(world, {{1, west, 3}, Produce{{1}, {2}}});
    send(world, {{1, east, 1}, Cancel{{1}}});
    send(world, {{1, east, 2}, Dispatch{{2}, ridge}});
    const auto report = world.step();
    check(report.rejected.size() == 3 && world.snapshot().assets.at({1}).queue.size() == 2 &&
          world.snapshot().inventories.at(west).at(ore) == 10, "Funds, structures or issuer checks.");
    check(!world.submit({{1, west, 4}, Stop{{1}}}, error), "Accepted late order.");
    send(world, {{2, west, 4}, Cancel{{1}}});
    advance(world, 40);
    check(world.snapshot().inventories.at(west).at(ore) == 40 &&
          world.snapshot().assets.size() == 3, "Queue cancellation and refund.");
    auto mixed = iron_basin();
    mixed.resources[{2}] = {"Ceramic", 100};
    mixed.prototypes.at({2}).cost[{2}] = 1;
    StrategyWorld missing(mixed);
    send(missing, first);
    check(missing.step().rejected.size() == 1 &&
          missing.snapshot().inventories.at(west).at(ore) == 70, "Partial multi-resource payment.");
}

void competing_claims() {
    const auto prepare = [](StrategyWorld& world) {
        send(world, {{1, west, 1}, Produce{{1}, {2}}});
        send(world, {{1, east, 1}, Produce{{2}, {2}}});
        send(world, {{41, west, 2}, Dispatch{{3}, ridge}});
        send(world, {{41, east, 2}, Dispatch{{4}, ridge}});
        send(world, {{71, west, 3}, Capture{{3}}});
        send(world, {{71, east, 3}, Capture{{4}}});
        advance(world, 110);
    };
    StrategyWorld rival(iron_basin());
    prepare(rival);
    check(rival.snapshot().regions.at(ridge).contested &&
          !rival.snapshot().regions.at(ridge).held, "Enemy presence should interrupt capture.");
    send(rival, {{111, east, 4}, Dispatch{{4}, {3}}});
    advance(rival, 150);
    check(rival.snapshot().regions.at(ridge).owner == west, "Departed enemies block capture.");
    auto friends = iron_basin();
    friends.players.at(east).team = friends.players.at(west).team;
    friends.players.at(east).starting_stock[ore] = 100;
    StrategyWorld allied(friends);
    prepare(allied);
    check(!allied.snapshot().regions.at(ridge).contested &&
          allied.snapshot().regions.at(ridge).owner == west, "Allied capture tie.");
    send(allied, {{111, east, 4}, Produce{{4}, {3}}});
    advance(allied, 170);
    check(allied.snapshot().assets.at({5}).owner == east, "Ally cannot build on friendly land.");
}

void destruction_and_pause() {
    StrategyWorld game(iron_basin());
    const auto start = game.snapshot();
    invalid([&] { game.step(std::array{EntityId{88}}); });
    check(game.snapshot() == start, "Invalid loss changed world.");
    send(game, {{1, west, 1}, Produce{{1}, {2}}});
    const auto result = game.step(std::array{EntityId{2}, EntityId{1}, EntityId{2}});
    check(result.rejected.size() == 1 && result.events.size() == 2 &&
          game.objectives().completion == rules::Completion{{}, {1}, 1},
          "Simultaneous loss did not resolve to draw.");
    auto p = iron_basin();
    p.objectives.regions.insert({1});
    p.objectives.milestones.push_back({{7}, 1, 0, 0, "Occupy",
        {rules::Clock{rules::Compare::equal, 10}}, {rules::Claim{{1}, east}}});
    p.objectives.milestones.push_back({{8}, 1, 0, 0, "Liberate",
        {rules::Clock{rules::Compare::equal, 30}}, {rules::Claim{{1}, west}}});
    p.nodes.at({1}).remaining = 13;
    StrategyWorld occupied(p);
    send(occupied, {{1, west, 1}, Produce{{1}, {2}}});
    advance(occupied, 30);
    check(occupied.snapshot().assets.at({1}).queue.front().remaining == 30,
          "Hostile takeover failed to pause production.");
    advance(occupied, 60);
    send(occupied, {{61, west, 2}, Collect{{3}, {1}}});
    advance(occupied, 100);
    check(occupied.snapshot().inventories.at(west).at(ore) == 53 &&
          !occupied.snapshot().assets.at({3}).collecting.value, "Deposit overdraft or partial yield.");
    advance(occupied, 2400);
    check(occupied.objectives().completion == rules::Completion{{}, {6}, 2400}, "Timeout draw.");
}

} // namespace

int main() {
    try {
        roundtrip();
        replay();
        permissions_and_costs();
        competing_claims();
        destruction_and_pause();
        std::cout << "Strategy tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << "Strategy tests failed. " << error.what() << '\n';
        return 1;
    }
}
