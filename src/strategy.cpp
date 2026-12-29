#include "strategy.hpp"

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace sy::strategy {
namespace {
constexpr std::size_t max_assets = 4096;
constexpr std::size_t max_orders = 16384;
constexpr std::size_t max_jobs = 8;
constexpr std::size_t max_source = 2 * 1024 * 1024;
constexpr int max_quantity = 1'000'000'000;
constexpr int max_delay = 1'000'000;

void require(bool ok, std::string_view why) {
    if (!ok) throw std::invalid_argument(std::string(why));
}

bool name_ok(const std::string& s) {
    return !s.empty() && s.size() <= 128 &&
        std::none_of(s.begin(), s.end(), [](unsigned char c) { return c < 32; });
}
bool delay(int ticks) { return ticks >= 1 && ticks <= max_delay; }
bool id_ok(auto id) { return id.value && id.value <= 1'000'000'000u; }

Asset create_asset(const Placement& placement) {
    Asset result;
    result.owner = placement.owner;
    result.prototype = placement.prototype;
    result.region = placement.region;
    return result;
}

void stand_down(Asset& asset) {
    asset.collecting = {};
    asset.harvest_remaining = 0;
    asset.capturing = false;
}
} // namespace

void validate(const Definition& p) {
    require(p.version == strategy_version, "Unsupported strategy schema version.");
    require(name_ok(p.name), "Expected a one-line scenario name.");
    require(!p.players.empty() && p.players.size() <= 64 && !p.regions.empty() &&
            p.regions.size() <= 1024 && !p.prototypes.empty() && p.prototypes.size() <= 256 &&
            !p.resources.empty() && p.resources.size() <= 64 && p.nodes.size() <= max_assets &&
            p.placements.size() <= max_assets, "Invalid strategy catalogue size.");
    const auto check_stock = [&](const Inventory& stock, int minimum) {
        for (auto [id, value] : stock)
            require(p.resources.contains(id) && value >= minimum && value <= p.resources.at(id).capacity,
                    "Unknown resource or quantity outside inventory limits.");
    };
    for (const auto& [id, r] : p.resources)
        require(id_ok(id) && name_ok(r.name) && r.capacity > 0 && r.capacity <= max_quantity,
                "Invalid resource declaration or storage capacity.");
    for (const auto& [id, a] : p.players) {
        require(id_ok(id) && id_ok(a.team) && name_ok(a.name) && p.objectives.players.contains(id),
                "Each player needs a positive team ID, name and matching objective player.");
        check_stock(a.starting_stock, 0);
    }
    require(p.players.size() == p.objectives.players.size(), "Unexpected objective player.");
    for (const auto& [id, r] : p.regions)
        require(id_ok(id) && name_ok(r.name) && delay(r.capture_ticks) &&
                (!r.owner.value || p.players.contains(r.owner)), "Invalid region, owner or capture duration.");
    for (const auto& [id, t] : p.prototypes) {
        require(id_ok(id) && name_ok(t.name) && delay(t.build_ticks) &&
                (t.travel_ticks == 0 || delay(t.travel_ticks)) &&
                (t.yields.empty() ? t.harvest_ticks == 0 : delay(t.harvest_ticks)) &&
                (!t.can_capture || t.travel_ticks), "Invalid prototype timing or capabilities.");
        check_stock(t.cost, 1);
        check_stock(t.yields, 1);
        for (auto product : t.recipes)
            require(p.prototypes.contains(product), "Recipe references an unknown product.");
    }
    for (const auto& [id, node] : p.nodes)
        require(id_ok(id) && p.resources.contains(node.resource) && p.regions.contains(node.region) &&
                node.remaining > 0 && node.remaining <= max_quantity, "Invalid resource deposit.");
    for (const auto& [id, a] : p.placements)
        require(id_ok(id) && p.players.contains(a.owner) && p.prototypes.contains(a.prototype) &&
                p.regions.contains(a.region), "Invalid starting asset.");
    for (const auto& [id, gate] : p.gates)
        require(p.objectives.signals.contains(id) && p.players.contains(gate.player) &&
                p.resources.contains(gate.resource) && gate.at_least >= 0 &&
                gate.at_least <= p.resources.at(gate.resource).capacity, "Invalid inventory signal.");
    for (auto region : p.objectives.regions)
        require(p.regions.contains(region), "Objective references a missing region.");
    for (auto entity : p.objectives.entities)
        require(p.placements.contains(entity), "Objective references a missing initial asset.");
    require(p.test_ticks > 0 && p.test_ticks <= 120000 && p.scripted_orders.size() <= max_orders,
            "Test duration must be 1 to 120000 ticks with at most 16384 orders.");
    std::set<OrderKey> keys;
    for (const auto& order : p.scripted_orders) {
        const auto& k = order.when;
        require(k.tick > 0 && k.tick <= p.test_ticks && p.players.contains(k.issuer) &&
                k.sequence > 0 && k.sequence <= 2'000'000'000u && keys.insert(k).second,
                "Invalid or duplicate scripted order.");
        const auto actor = std::visit([](auto c) { return c.actor; }, order.command);
        require(actor.value && actor.value <= 2'000'000'000u, "Missing scripted actor ID.");
        if (auto c = std::get_if<Produce>(&order.command))
            require(p.prototypes.contains(c->product), "Unknown scripted product.");
        if (auto c = std::get_if<Collect>(&order.command))
            require(p.nodes.contains(c->node), "Unknown scripted deposit.");
        if (auto c = std::get_if<Dispatch>(&order.command))
            require(p.regions.contains(c->region), "Unknown scripted destination.");
    }
    (void)rules::Engine(p.objectives);
}

StrategyWorld::StrategyWorld(Definition definition)
    : definition_(std::move(definition)), evaluator_(definition_.objectives) {
    validate(definition_);
    state_.objectives = evaluator_.state();
    state_.nodes = definition_.nodes;
    for (const auto& [id, a] : definition_.players) {
        auto& stock = state_.inventories[id];
        stock = a.starting_stock;
        for (const auto& [resource, spec] : definition_.resources) stock.try_emplace(resource, 0);
    }
    for (const auto& [id, r] : definition_.regions) state_.regions[id].owner = r.owner;
    for (const auto& [id, a] : definition_.placements) {
        state_.assets.emplace(id, create_asset(a));
        state_.next_id = id.value + 1;
    }
}

bool StrategyWorld::allied(PlayerId a, PlayerId b) const {
    return a.value && b.value && definition_.players.at(a).team == definition_.players.at(b).team;
}

bool StrategyWorld::submit(Order order, std::string& error) {
    error.clear();
    const auto k = order.when;
    if (objectives().completion) error = "Match already complete.";
    else if (k.tick <= state_.tick || k.tick > max_quantity) error = "Choose a future simulation tick.";
    else if (!definition_.players.contains(k.issuer) || !k.sequence) error = "Unknown issuer or missing sequence.";
    else if (state_.pending.size() >= max_orders) error = "Pending order limit reached.";
    else if (!state_.pending.emplace(k, order.command).second) error = "Duplicate tick, issuer and sequence.";
    return error.empty();
}

std::string StrategyWorld::execute(PlayerId issuer, const Command& command) {
    const auto id = std::visit([](auto c) { return c.actor; }, command);
    const auto found = state_.assets.find(id);
    if (found == state_.assets.end()) return "Actor is absent or destroyed.";
    auto& a = found->second;
    if (a.owner != issuer) return "Only the owner can command this actor.";
    const auto& type = definition_.prototypes.at(a.prototype);
    const bool local = allied(issuer, state_.regions.at(a.region).owner);
    auto& stock = state_.inventories.at(issuer);
    if (std::holds_alternative<Stop>(command)) {
        stand_down(a);
        a.destination = {};
        a.travel_remaining = 0;
        return {};
    }
    if (a.destination.value) return "Actor is in transit.";
    if (auto c = std::get_if<Produce>(&command)) {
        if (!type.recipes.contains(c->product)) return "Product is unavailable from this producer.";
        if (!local) return "Production requires allied control.";
        if (a.queue.size() >= max_jobs) return "Production queue is full.";
        const auto& product = definition_.prototypes.at(c->product);
        for (auto [resource, amount] : product.cost)
            if (stock.at(resource) < amount) return "Insufficient resources.";
        for (auto [resource, amount] : product.cost) stock.at(resource) -= amount;
        stand_down(a);
        a.queue.push_back({c->product, product.build_ticks});
        return {};
    }
    if (std::holds_alternative<Cancel>(command)) {
        if (a.queue.empty()) return "Production queue is empty.";
        const auto& cost = definition_.prototypes.at(a.queue.back().product).cost;
        for (auto [resource, amount] : cost)
            if (stock.at(resource) > definition_.resources.at(resource).capacity - amount)
                return "Make room for a full refund first.";
        for (auto [resource, amount] : cost) stock.at(resource) += amount;
        a.queue.pop_back();
        return {};
    }
    if (!a.queue.empty()) return "Complete or cancel construction first.";
    if (auto c = std::get_if<Collect>(&command)) {
        const auto it = state_.nodes.find(c->node);
        if (it == state_.nodes.end() || it->second.region != a.region || !it->second.remaining)
            return "No active deposit in this region.";
        if (!type.yields.contains(it->second.resource)) return "Wrong harvester for this resource.";
        if (!type.travel_ticks && !local) return "The extractor is outside allied territory.";
        if (a.collecting != c->node) {
            stand_down(a);
            a.collecting = c->node;
            a.harvest_remaining = type.harvest_ticks;
        }
        return {};
    }
    if (auto c = std::get_if<Dispatch>(&command)) {
        if (!type.travel_ticks) return "A structure cannot be dispatched.";
        if (!state_.regions.contains(c->region) || c->region == a.region ||
            objectives().blocked.contains(c->region)) return "Invalid or closed destination.";
        stand_down(a);
        a.destination = c->region;
        a.travel_remaining = type.travel_ticks;
        return {};
    }
    if (!type.can_capture || local) return "This actor cannot capture this region.";
    stand_down(a);
    a.capturing = true;
    return {};
}

void StrategyWorld::work(Report& report) {
    // Births become visible after processing all existing actors. A new unit
    // cannot receive a command or begin a second production chain in this tick.
    std::vector<Placement> births;
    for (auto& [id, a] : state_.assets) {
        const auto& t = definition_.prototypes.at(a.prototype);
        if (a.destination.value) {
            if (!objectives().blocked.contains(a.destination) && --a.travel_remaining == 0) {
                a.region = a.destination;
                a.destination = {};
                report.events.push_back({EventKind::arrived, a.owner, id, a.region, {}, 0});
            }
            continue;
        }
        const bool allied_land = allied(a.owner, state_.regions.at(a.region).owner);
        if (!a.queue.empty()) {
            if (!allied_land) continue;
            auto& job = a.queue.front();
            if (job.remaining > 1) --job.remaining;
            else if (state_.assets.size() + births.size() < max_assets && state_.next_id < 2'000'000'000u) {
                births.push_back({a.owner, job.product, a.region});
                a.queue.pop_front();
            }
        } else if (a.collecting.value && (t.travel_ticks || allied_land)) {
            auto& node = state_.nodes.at(a.collecting);
            if (node.remaining && --a.harvest_remaining == 0) {
                auto& balance = state_.inventories.at(a.owner).at(node.resource);
                const int room = definition_.resources.at(node.resource).capacity - balance;
                const int amount = std::min({room, node.remaining, t.yields.at(node.resource)});
                balance += amount;
                node.remaining -= amount;
                a.harvest_remaining = t.harvest_ticks;
                if (amount)
                    report.events.push_back({EventKind::delivered, a.owner, id, a.region, node.resource, amount});
            }
            if (!node.remaining) stand_down(a);
        }
    }
    for (const auto& birth : births) {
        const EntityId id{state_.next_id++};
        state_.assets.emplace(id, create_asset(birth));
        report.events.push_back({EventKind::produced, birth.owner, id, birth.region, {}, 0});
    }
}

void StrategyWorld::control(Report& report) {
    struct Presence {
        std::set<TeamId> teams;
        std::map<PlayerId, EntityId> claimants;
    };
    std::map<RegionId, Presence> regions;
    for (const auto& [id, a] : state_.assets) {
        if (a.destination.value || !definition_.prototypes.at(a.prototype).can_capture) continue;
        auto& present = regions[a.region];
        present.teams.insert(definition_.players.at(a.owner).team);
        if (a.capturing) present.claimants.try_emplace(a.owner, id);
    }
    for (auto& [region, c] : state_.regions) {
        const auto& present = regions[region];
        c.contested = present.teams.size() > 1;
        if (c.contested || present.claimants.empty() ||
            allied(c.owner, present.claimants.begin()->first)) {
            c.held = 0;
            c.claimant = {};
            continue;
        }
        const auto [player, actor] = *present.claimants.begin();
        if (!allied(c.claimant, player)) c.held = 0;
        c.claimant = player;
        if (++c.held < definition_.regions.at(region).capture_ticks) continue;
        c.owner = player;
        c.claimant = {};
        c.held = 0;
        for (auto& [id, a] : state_.assets)
            if (a.region == region && allied(a.owner, player)) a.capturing = false;
        report.events.push_back({EventKind::captured, player, actor, region, {}, 0});
    }
}

void StrategyWorld::evaluate(Report& report) {
    rules::Inputs facts;
    const auto& script = definition_.objectives;
    for (const auto& [id, gate] : definition_.gates)
        facts.signals[id] = state_.inventories.at(gate.player).at(gate.resource) >= gate.at_least;
    for (auto entity : script.entities)
        if (!state_.assets.contains(entity)) facts.destroyed.insert(entity);
    for (auto region : script.regions) facts.owners[region] = state_.regions.at(region).owner;
    for (const auto& [id, a] : state_.assets)
        if (!a.destination.value && script.regions.contains(a.region)) ++facts.occupancy[{a.region, a.owner}];
    report.effects = evaluator_.step(facts);
    for (const auto& effect : report.effects) {
        if (auto claim = std::get_if<rules::Claim>(&effect.action)) {
            auto& c = state_.regions.at(claim->region);
            c.owner = claim->player;
            c.claimant = {};
            c.held = 0;
        }
    }
    state_.objectives = evaluator_.state();
}

Report StrategyWorld::step(std::span<const EntityId> destroyed) {
    Report report;
    if (objectives().completion) return report;
    if (state_.tick >= max_quantity) throw std::overflow_error("Strategy clock exhausted.");
    const std::set<EntityId> losses(destroyed.begin(), destroyed.end());
    for (auto id : losses)
        require(state_.assets.contains(id), "Host reported destruction of an absent asset.");
    ++state_.tick;
    for (auto id : losses) {
        const auto& a = state_.assets.at(id);
        report.events.push_back({EventKind::destroyed, a.owner, id, a.region, {}, 0});
        state_.assets.erase(id);
    }
    while (!state_.pending.empty() && state_.pending.begin()->first.tick == state_.tick) {
        auto order = state_.pending.extract(state_.pending.begin());
        auto error = execute(order.key().issuer, order.mapped());
        if (!error.empty()) report.rejected.emplace(order.key(), std::move(error));
    }
    work(report);
    control(report);
    evaluate(report);
    return report;
}

Definition parse_definition(std::string_view source) {
    require(source.size() <= max_source, "Strategy source exceeds 2 MiB.");
    Definition p;
    std::istringstream lines{std::string(source)};
    std::string row, key;
    bool header = false, objectives = false, duration = false;
    int number = 0;
    try {
        while (std::getline(lines, row)) {
            ++number;
            const auto pos = row.find_first_not_of(" \t\r");
            if (pos == row.npos || row[pos] == '#') continue;
            require(row.size() <= 512, "Record exceeds 512 bytes.");
            std::istringstream in(row);
            in.imbue(std::locale::classic());
            const auto integer = [&] {
                int n{};
                require(bool(in >> n), "Expected integer.");
                return n;
            };
            const auto id = [&] {
                const int value = integer();
                require(value > 0, "IDs must be positive.");
                return static_cast<std::uint32_t>(value);
            };
            const auto label = [&] {
                std::string value;
                require(bool(in >> std::quoted(value)) && name_ok(value), "Expected a quoted name.");
                return value;
            };
            in >> key;
            if (!header) {
                require(key == "SWITCHYARD-STRATEGY" && id() == strategy_version,
                        "Expected SWITCHYARD-STRATEGY 1.");
                header = true;
            } else if (key == "name") {
                require(p.name.empty(), "Scenario name already set.");
                p.name = label();
            } else if (key == "resource") {
                const ResourceId r{id()};
                const int capacity = integer();
                require(p.resources.emplace(r, Resource{label(), capacity}).second, "Duplicate resource.");
            } else if (key == "player") {
                const PlayerId player{id()};
                const TeamId team{id()};
                require(p.players.emplace(player, Player{label(), team, {}}).second, "Duplicate player.");
            } else if (key == "stock") {
                const PlayerId player{id()};
                const ResourceId resource{id()};
                require(p.players.contains(player) &&
                        p.players.at(player).starting_stock.emplace(resource, integer()).second,
                        "Undeclared player or duplicate stock.");
            } else if (key == "region") {
                const RegionId region{id()};
                const auto owner = integer(), time = integer();
                require(owner >= 0 && p.regions.emplace(region, Region{label(),
                        PlayerId{static_cast<std::uint32_t>(owner)}, time}).second, "Invalid or duplicate region.");
            } else if (key == "prototype") {
                const PrototypeId type{id()};
                Prototype spec;
                spec.build_ticks = integer();
                spec.travel_ticks = integer();
                spec.harvest_ticks = integer();
                const int capture = integer();
                require(capture == 0 || capture == 1, "Capture capability must be 0 or 1.");
                spec.can_capture = capture != 0;
                spec.name = label();
                require(p.prototypes.emplace(type, std::move(spec)).second, "Duplicate prototype.");
            } else if (key == "cost" || key == "yield" || key == "recipe") {
                const PrototypeId type{id()};
                require(p.prototypes.contains(type), "Declare the prototype first.");
                auto& spec = p.prototypes.at(type);
                if (key == "recipe") {
                    require(spec.recipes.emplace(PrototypeId{id()}).second, "Duplicate recipe.");
                } else {
                    const ResourceId resource{id()};
                    auto& amounts = key == "cost" ? spec.cost : spec.yields;
                    require(amounts.emplace(resource, integer()).second, "Duplicate resource amount.");
                }
            } else if (key == "node") {
                const NodeId deposit{id()};
                const Deposit data{{id()}, {id()}, integer()};
                require(p.nodes.emplace(deposit, data).second, "Duplicate deposit.");
            } else if (key == "place") {
                const EntityId entity{id()};
                const Placement placement{{id()}, {id()}, {id()}};
                require(p.placements.emplace(entity, placement).second, "Duplicate asset.");
            } else if (key == "gate") {
                const SignalId signal{id()};
                const StockGate gate{{id()}, {id()}, integer()};
                require(p.gates.emplace(signal, gate).second, "Duplicate gate.");
            } else if (key == "ticks") {
                require(!duration, "Duplicate test duration.");
                p.test_ticks = integer();
                duration = true;
            } else if (key == "order") {
                require(p.scripted_orders.size() < max_orders, "Too many scripted commands.");
                Order order;
                order.when = {integer(), {id()}, id()};
                std::string verb;
                require(bool(in >> verb), "Missing command verb.");
                const EntityId actor{id()};
                if (verb == "produce") order.command = Produce{actor, {id()}};
                else if (verb == "collect") order.command = Collect{actor, {id()}};
                else if (verb == "dispatch") order.command = Dispatch{actor, {id()}};
                else if (verb == "capture") order.command = Capture{actor};
                else if (verb == "cancel") order.command = Cancel{actor};
                else if (verb == "stop") order.command = Stop{actor};
                else throw std::invalid_argument("Unknown scripted command.");
                p.scripted_orders.push_back(order);
            } else if (key == "objectives") {
                objectives = true;
            } else {
                throw std::invalid_argument("Unknown strategy declaration.");
            }
            require(!(in >> key), "Unexpected trailing data.");
            if (objectives) break;
        }
        require(header && objectives, "Missing strategy header or objectives block.");
    } catch (const std::invalid_argument& problem) {
        throw std::invalid_argument("Strategy line " + std::to_string(number) + " " + problem.what());
    }
    std::ostringstream rest;
    rest << lines.rdbuf();
    p.objectives = rules::parse(rest.str());
    validate(p);
    return p;
}

std::string serialize_definition(const Definition& p) {
    validate(p);
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "SWITCHYARD-STRATEGY " << p.version << "\nname " << std::quoted(p.name) << '\n';
    for (const auto& [id, r] : p.resources)
        out << "resource " << id.value << ' ' << r.capacity << ' ' << std::quoted(r.name) << '\n';
    for (const auto& [id, a] : p.players) {
        out << "player " << id.value << ' ' << a.team.value << ' ' << std::quoted(a.name) << '\n';
        for (auto [resource, amount] : a.starting_stock)
            out << "stock " << id.value << ' ' << resource.value << ' ' << amount << '\n';
    }
    for (const auto& [id, r] : p.regions)
        out << "region " << id.value << ' ' << r.owner.value << ' ' << r.capture_ticks
            << ' ' << std::quoted(r.name) << '\n';
    for (const auto& [id, t] : p.prototypes) {
        out << "prototype " << id.value << ' ' << t.build_ticks << ' ' << t.travel_ticks << ' '
            << t.harvest_ticks << ' ' << t.can_capture << ' ' << std::quoted(t.name) << '\n';
        for (auto [resource, amount] : t.cost)
            out << "cost " << id.value << ' ' << resource.value << ' ' << amount << '\n';
        for (auto [resource, amount] : t.yields)
            out << "yield " << id.value << ' ' << resource.value << ' ' << amount << '\n';
        for (auto product : t.recipes)
            out << "recipe " << id.value << ' ' << product.value << '\n';
    }
    for (const auto& [id, node] : p.nodes)
        out << "node " << id.value << ' ' << node.region.value << ' ' << node.resource.value
            << ' ' << node.remaining << '\n';
    for (const auto& [id, a] : p.placements)
        out << "place " << id.value << ' ' << a.owner.value << ' ' << a.prototype.value
            << ' ' << a.region.value << '\n';
    for (const auto& [id, g] : p.gates)
        out << "gate " << id.value << ' ' << g.player.value << ' ' << g.resource.value
            << ' ' << g.at_least << '\n';
    out << "ticks " << p.test_ticks << '\n';
    auto orders = p.scripted_orders;
    std::sort(orders.begin(), orders.end(), [](const auto& a, const auto& b) { return a.when < b.when; });
    for (const auto& [k, command] : orders) {
        out << "order " << k.tick << ' ' << k.issuer.value << ' ' << k.sequence << ' ';
        if (auto c = std::get_if<Produce>(&command)) out << "produce " << c->actor.value << ' ' << c->product.value;
        if (auto c = std::get_if<Collect>(&command)) out << "collect " << c->actor.value << ' ' << c->node.value;
        if (auto c = std::get_if<Dispatch>(&command)) out << "dispatch " << c->actor.value << ' ' << c->region.value;
        if (auto c = std::get_if<Capture>(&command)) out << "capture " << c->actor.value;
        if (auto c = std::get_if<Cancel>(&command)) out << "cancel " << c->actor.value;
        if (auto c = std::get_if<Stop>(&command)) out << "stop " << c->actor.value;
        out << '\n';
    }
    out << "objectives\n" << rules::serialize(p.objectives);
    const auto text = out.str();
    require(text.size() <= max_source, "Compiled strategy source exceeds 2 MiB.");
    return text;
}

Definition iron_basin() {
    return parse_definition(R"(SWITCHYARD-STRATEGY 1
name "Iron Basin"
resource 1 500 "Magnetite"
player 1 1 "Kiln Collective"
stock 1 1 70
player 2 2 "Dredge Union"
stock 2 1 70
region 1 1 40 "Western Works"
region 2 0 40 "Crown Ridge"
region 3 2 40 "Eastern Works"
prototype 1 100 0 0 0 "Foundry"
recipe 1 2
prototype 2 40 30 20 1 "Ore carrier"
cost 2 1 30
yield 2 1 10
recipe 2 3
prototype 3 60 0 20 0 "Bucket extractor"
cost 3 1 60
yield 3 1 25
node 1 1 1 100
node 2 2 1 300
node 3 3 1 100
place 1 1 1 1
place 2 2 1 3
gate 1 1 1 100
gate 2 2 1 100
ticks 2400
order 1 1 1 produce 1 2
order 1 2 1 produce 2 2
order 41 1 2 collect 3 1
order 41 2 2 collect 4 3
order 81 1 3 dispatch 3 2
order 111 1 4 capture 3
order 151 1 5 produce 3 3
order 211 1 6 collect 5 2
objectives
SWITCHYARD-RULES 1
player 1
player 2
region 2
entity 1
entity 2
signal 1 0
signal 2 0
rule 1 1 0 0 "Both foundries lost"
  if destroyed 1 1
  if destroyed 2 1
  do finish 0
end
rule 2 2 0 0 "Western foundry lost"
  if destroyed 1 1
  do finish 2
end
rule 3 2 0 0 "Eastern foundry lost"
  if destroyed 2 1
  do finish 1
end
rule 4 10 20 0 "Kiln export contract"
  if owner 2 1 1
  if signal 1 1
  if occupancy 2 2 eq 0
  do finish 1
end
rule 5 10 20 0 "Dredge export contract"
  if owner 2 2 1
  if signal 2 1
  if occupancy 2 1 eq 0
  do finish 2
end
rule 6 20 0 0 "Concession expires"
  if clock ge 2400
  do finish 0
end
)");
}

std::vector<Order> iron_basin_orders() {
    return iron_basin().scripted_orders;
}

static bool run_definition(const Definition& definition, std::ostream& out, std::string& error) {
    error.clear();
    try {
        StrategyWorld world(definition);
        for (const auto& order : definition.scripted_orders)
            if (!world.submit(order, error)) return false;
        const auto& p = world.definition();
        const auto& s = world.snapshot();
        out << p.name << '\n';
        while (!s.objectives.completion && s.tick < p.test_ticks) {
            const auto report = world.step();
            if (!report.rejected.empty()) {
                const auto& [key, reason] = *report.rejected.begin();
                error = "Tick " + std::to_string(key.tick) + ", player " + std::to_string(key.issuer.value) +
                        ", order " + std::to_string(key.sequence) + " — " + reason;
                return false;
            }
            for (const auto& e : report.events) {
                out << "Tick " << s.tick << "  " << p.players.at(e.player).name << "  ";
                switch (e.kind) {
                case EventKind::produced:
                    out << "Built " << p.prototypes.at(s.assets.at(e.actor).prototype).name; break;
                case EventKind::delivered:
                    out << '+' << e.quantity << ' ' << p.resources.at(e.resource).name
                        << "  Stock " << s.inventories.at(e.player).at(e.resource); break;
                case EventKind::arrived: out << "Reached " << p.regions.at(e.region).name; break;
                case EventKind::captured: out << "Captured " << p.regions.at(e.region).name; break;
                case EventKind::destroyed: out << "Lost asset " << e.actor.value; break;
                }
                out << '\n';
            }
        }
        out << "Final tick " << s.tick;
        if (const auto result = s.objectives.completion) {
            if (result->winner.value) out << "  Winner " << p.players.at(result->winner).name;
            else out << "  Draw";
            out << "  Rule " << result->source.value;
        } else {
            out << "  Still playing";
        }
        out << '\n';
        require(out.good(), "Could not write the strategy report.");
        return true;
    } catch (const std::exception& problem) {
        error = problem.what();
        return false;
    }
}

bool run_iron_basin(std::ostream& out, std::string& error) {
    return run_definition(iron_basin(), out, error);
}

bool load_strategy_file(const std::filesystem::path& file, Definition& p, std::string& error) {
    error.clear();
    try {
        std::ifstream in(file, std::ios::binary | std::ios::ate);
        require(in.good(), "Could not open the strategy project.");
        const std::streamoff size = in.tellg();
        require(size > 0 && size <= static_cast<std::streamoff>(max_source), "Invalid strategy project size.");
        std::string source(static_cast<std::size_t>(size), '\0');
        in.seekg(0);
        require(in.read(source.data(), size).good(), "Could not read the entire strategy project.");
        if (source.starts_with("\xef\xbb\xbf")) source.erase(0, 3);
        p = parse_definition(source);
        return true;
    } catch (const std::exception& problem) {
        error = problem.what();
        return false;
    }
}

bool run_file(const std::filesystem::path& file, std::ostream& out, std::string& error) {
    Definition p;
    return load_strategy_file(file, p, error) && run_definition(p, out, error);
}

} // namespace sy::strategy
