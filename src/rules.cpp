#include "rules.hpp"

#include <algorithm>
#include <charconv>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <tuple>

namespace sy::rules {
namespace {

constexpr int limit = 1'000'000'000; // also keeps additions and deadlines in int range
constexpr std::size_t source_limit = 1024 * 1024;
constexpr std::size_t max_rules = 256;
constexpr std::size_t max_ports = 16;
constexpr std::size_t max_arguments = 8;

template<class... T> struct Cases : T... { using T::operator()...; };
template<class... T> Cases(T...) -> Cases<T...>;

void require(bool ok, std::string_view reason) {
    if (!ok) throw std::invalid_argument(std::string(reason));
}

const char* symbol(Compare op) {
    switch (op) {
    case Compare::equal: return "eq";
    case Compare::less: return "lt";
    case Compare::at_least: return "ge";
    }
    throw std::invalid_argument("Expected eq, lt or ge.");
}

bool compare(int a, Compare op, int b) {
    switch (op) {
    case Compare::equal: return a == b;
    case Compare::less: return a < b;
    case Compare::at_least: return a >= b;
    }
    return false;
}

bool predicate_name(std::string_view name) {
    if (name.empty() || name.size() > 88) return false;
    bool segment = false, qualified = false;
    for (char c : name) {
        if (c == '.') {
            if (!segment) return false;
            qualified = true;
            segment = false;
            continue;
        }
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return false;
        segment = true;
    }
    return qualified && segment;
}

void order_rules(Program& p) {
    std::sort(p.milestones.begin(), p.milestones.end(),
              [](const Milestone& a, const Milestone& b) {
                  return std::tie(a.priority, a.id) < std::tie(b.priority, b.id);
              });
}

void validate(const Program& p) {
    require(!p.players.empty() && p.players.size() <= 64 &&
            p.entities.size() <= 4096 && p.regions.size() <= 1024 &&
            p.counters.size() <= 1024 && p.signals.size() <= 1024,
            "Invalid declaration count. Declare at least one player.");
    const auto valid_id = [](auto id) { return id.value > 0 && id.value <= 2'000'000'000u; };
    for (auto id : p.players) require(valid_id(id), "Invalid player ID.");
    for (auto id : p.entities) require(valid_id(id), "Invalid entity ID.");
    for (auto id : p.regions) require(valid_id(id), "Invalid region ID.");
    for (auto [id, value] : p.signals) require(valid_id(id), "Invalid signal ID.");
    for (auto [id, c] : p.counters)
        require(valid_id(id) && c.initial >= 0 && c.initial <= c.maximum &&
                c.maximum >= 1 && c.maximum <= limit, "Invalid counter definition.");
    require(!p.milestones.empty() && p.milestones.size() <= max_rules, "Expected 1 to 256 rules.");
    std::set<MilestoneId> seen;
    for (const auto& m : p.milestones) {
        const auto prefix = "Rule " + std::to_string(m.id.value) + " ";
        require(valid_id(m.id) && seen.insert(m.id).second, prefix + "needs a unique positive ID.");
        require(m.priority >= 0 && m.priority <= limit && m.delay >= 0 && m.delay <= limit &&
                m.cooldown >= 0 && m.cooldown <= limit, prefix + "has invalid priority or timing.");
        require(!m.label.empty() && m.label.size() <= 128 &&
                std::none_of(m.label.begin(), m.label.end(), [](unsigned char c) { return c < 32; }),
                prefix + "requires a one-line label of 1 to 128 bytes.");
        require(!m.all.empty() && m.all.size() <= max_ports &&
                !m.actions.empty() && m.actions.size() <= max_ports,
                prefix + "needs 1 to 16 conditions and 1 to 16 actions.");
        const auto player = [&](PlayerId id) { return !id.value || p.players.contains(id); };
        const auto bounded = [](Compare op, int v) { symbol(op); return v >= 0 && v <= limit; };
        for (const auto& condition : m.all) {
            const bool ok = std::visit(Cases{
                [&](Clock c) { return bounded(c.op, c.ticks); },
                [&](Counter c) { return p.counters.contains(c.id) && bounded(c.op, c.value); },
                [&](Signal c) { return p.signals.contains(c.id); },
                [&](Owner c) { return p.regions.contains(c.region) && player(c.player); },
                [&](Occupancy c) { return p.regions.contains(c.region) && p.players.contains(c.player)
                                         && bounded(c.op, c.count); },
                [&](Destroyed c) { return p.entities.contains(c.entity); },
                [&](Blocked c) { return p.regions.contains(c.region); },
                [&](const External& c) {
                    require(predicate_name(c.id), prefix + "needs a namespaced predicate ID.");
                    require(c.args.size() <= max_arguments, prefix + "allows at most eight predicate arguments.");
                    return true;
                }
            }, condition);
            require(ok, prefix + "contains an unknown condition reference or invalid comparison.");
        }
        for (const auto& action : m.actions) {
            const bool ok = std::visit(Cases{
                [&](SetSignal a) { return p.signals.contains(a.id); },
                [&](SetCounter a) { return p.counters.contains(a.id) && a.value >= 0 &&
                                            a.value <= p.counters.at(a.id).maximum; },
                [&](AddCounter a) { return p.counters.contains(a.id) && a.delta >= -limit && a.delta <= limit; },
                [&](SetBlocked a) { return p.regions.contains(a.region); },
                [&](Claim a) { return p.regions.contains(a.region) && player(a.player); },
                [&](Finish a) { return player(a.winner) && &action == &m.actions.back(); }
            }, action);
            require(ok, prefix + "has an invalid action. Finish must come last.");
        }
    }
}

bool matches(const Condition& condition, const State& state, const Inputs& input,
             MilestoneId source, const ExternalPredicate& external) {
    return std::visit(Cases{
        [&](Clock c) { return compare(state.tick, c.op, c.ticks); },
        [&](Counter c) { return compare(state.counters.at(c.id), c.op, c.value); },
        [&](Signal c) { return state.signals.at(c.id) == c.value; },
        [&](Owner c) { return (state.owners.at(c.region) == c.player) == c.expected; },
        [&](Occupancy c) {
            const auto it = input.occupancy.find({c.region, c.player});
            return compare(it == input.occupancy.end() ? 0 : it->second, c.op, c.count);
        },
        [&](Destroyed c) { return state.destroyed.contains(c.entity) == c.value; },
        [&](Blocked c) { return state.blocked.contains(c.region) == c.value; },
        [&](const External& c) {
            const auto failure = [&](std::string_view reason) {
                return std::runtime_error("Rule " + std::to_string(source.value) + " at tick " +
                    std::to_string(state.tick) + " could not evaluate " + c.id + ". " + std::string(reason));
            };
            try {
                return external(c.id, c.args, state);
            } catch (const std::exception& problem) {
                throw failure(problem.what());
            } catch (...) {
                throw failure("The predicate threw an unrecognised exception.");
            }
        }
    }, condition);
}

void execute(State& s, const Program& p, MilestoneId source, const Action& action) {
    std::visit(Cases{
        [&](SetSignal a) { s.signals.at(a.id) = a.value; },
        [&](SetCounter a) { s.counters.at(a.id) = a.value; },
        [&](AddCounter a) {
            auto& n = s.counters.at(a.id);
            n = std::clamp(n + a.delta, 0, p.counters.at(a.id).maximum);
        },
        [&](SetBlocked a) {
            if (a.value) s.blocked.insert(a.region);
            else s.blocked.erase(a.region);
        },
        [&](Claim a) { s.owners.at(a.region) = a.player; },
        [&](Finish a) { s.completion = Completion{a.winner, source, s.tick}; }
    }, action);
}

} // namespace

Engine::Engine(Program program, ExternalPredicate external) : program_(std::move(program)) {
    validate(program_);
    order_rules(program_);
    state_.signals = program_.signals;
    for (auto [id, c] : program_.counters) state_.counters.emplace(id, c.initial);
    for (auto id : program_.regions) state_.owners.emplace(id, PlayerId{});
    for (const auto& m : program_.milestones) {
        state_.progress.emplace(m.id, Progress{});
        if (external_) continue;
        for (const auto& test : m.all) {
            if (const auto* call = std::get_if<External>(&test)) {
                require(bool(external), "Rule " + std::to_string(m.id.value) +
                        " requires an external predicate provider for " + call->id + ".");
                external_ = std::move(external);
                break;
            }
        }
    }
}

std::vector<Effect> Engine::step(const Inputs& input) {
    if (state_.completion) return {};
    if (state_.tick >= limit) throw std::overflow_error("Rule clock limit reached.");
    for (auto [id, value] : input.signals)
        require(program_.signals.contains(id), "Unknown input signal.");
    for (auto [region, player] : input.owners)
        require(program_.regions.contains(region) && (!player.value || program_.players.contains(player)),
                "Invalid owner input.");
    for (auto id : input.destroyed)
        require(program_.entities.contains(id), "Unknown destroyed entity.");
    for (auto [key, count] : input.occupancy)
        require(program_.regions.contains(key.first) && program_.players.contains(key.second) &&
                count >= 0 && count <= limit, "Invalid occupancy input.");
    // Only programs using external code pay for a tentative state copy.
    // A rejected predicate cannot publish earlier actions or advance timers.
    std::optional<State> pending;
    if (external_) pending.emplace(state_);
    auto& s = pending ? *pending : state_;
    ++s.tick;
    for (auto [id, value] : input.signals) s.signals.at(id) = value;
    for (auto [region, player] : input.owners) s.owners.at(region) = player;
    s.destroyed.insert(input.destroyed.begin(), input.destroyed.end());
    std::vector<Effect> events;
    for (const auto& m : program_.milestones) {
        auto& status = s.progress.at(m.id);
        if (!m.cooldown && status.firings) continue;
        bool ready = true;
        for (const auto& test : m.all) {
            if (!matches(test, s, input, m.id, external_)) {
                ready = false;
                break;
            }
        }
        if (!ready) {
            status.held = 0;
            continue;
        }
        status.held = std::min(status.held + 1, m.delay);
        if (status.held < m.delay || s.tick < status.ready_tick) continue;
        ++status.firings;
        status.ready_tick = s.tick + m.cooldown;
        for (const auto& action : m.actions) {
            execute(s, program_, m.id, action);
            events.push_back({s.tick, m.id, action});
        }
        if (s.completion) break;
    }
    if (pending) state_ = std::move(*pending);
    return events;
}

namespace {

// One instruction per line. Comments and blank lines can separate records.
struct Line {
    std::istringstream in;
    explicit Line(std::string text) : in(std::move(text)) { in.imbue(std::locale::classic()); }
    std::string word() {
        std::string s;
        require(bool(in >> s), "Missing argument.");
        return s;
    }
    int number() {
        int n{};
        require(bool(in >> n), "Expected an integer.");
        return n;
    }
    template<class T> T id() {
        const int n = number();
        require(n >= 0, "IDs cannot be negative.");
        return T{static_cast<std::uint32_t>(n)};
    }
    bool flag() {
        const int n = number();
        require(n == 0 || n == 1, "Expected 0 or 1.");
        return n != 0;
    }
    Compare op() {
        const auto s = word();
        if (s == "eq") return Compare::equal;
        if (s == "lt") return Compare::less;
        if (s == "ge") return Compare::at_least;
        throw std::invalid_argument("Expected eq, lt or ge.");
    }
    Condition condition() {
        const auto k = word();
        if (k == "clock") return Clock{op(), number()};
        if (k == "counter") return Counter{id<CounterId>(), op(), number()};
        if (k == "signal") return Signal{id<SignalId>(), flag()};
        if (k == "owner") return Owner{id<RegionId>(), id<PlayerId>(), flag()};
        if (k == "occupancy") return Occupancy{id<RegionId>(), id<PlayerId>(), op(), number()};
        if (k == "destroyed") return Destroyed{id<EntityId>(), flag()};
        if (k == "blocked") return Blocked{id<RegionId>(), flag()};
        if (k == "external") {
            External c{word(), {}};
            require(predicate_name(c.id), "Expected a namespaced predicate ID such as studio.clock.every.");
            std::string token;
            while (in >> token) {
                require(c.args.size() < max_arguments, "Expected at most eight predicate arguments.");
                int n{};
                const auto* end = token.data() + token.size();
                const auto parsed = std::from_chars(token.data(), end, n);
                require(parsed.ec == std::errc{} && parsed.ptr == end,
                        "Expected a signed integer predicate argument.");
                c.args.push_back(n);
            }
            return c;
        }
        throw std::invalid_argument("Unknown condition.");
    }
    Action action() {
        const auto k = word();
        if (k == "signal") return SetSignal{id<SignalId>(), flag()};
        if (k == "set") return SetCounter{id<CounterId>(), number()};
        if (k == "add") return AddCounter{id<CounterId>(), number()};
        if (k == "block") return SetBlocked{id<RegionId>(), flag()};
        if (k == "claim") return Claim{id<RegionId>(), id<PlayerId>()};
        if (k == "finish") return Finish{id<PlayerId>()};
        throw std::invalid_argument("Unknown action.");
    }
};

} // namespace

Program parse(std::string_view source) {
    require(source.size() <= source_limit, "Rule source exceeds 1 MiB.");
    std::istringstream input{std::string(source)};
    std::string text;
    Program p;
    bool header = false;
    bool inside = false;
    int line_number = 0;
    try {
        while (std::getline(input, text)) {
            ++line_number;
            const auto first = text.find_first_not_of(" \t\r");
            if (first == text.npos || text[first] == '#') continue;
            require(text.size() <= 512, "Rule line exceeds 512 bytes.");
            Line line(text);
            const auto key = line.word();
            if (!header) {
                require(key == "SWITCHYARD-RULES" && line.number() == 1, "Expected SWITCHYARD-RULES 1.");
                header = true;
            } else if (inside) {
                auto& m = p.milestones.back();
                if (key == "if" || key == "when") {
                    require(m.all.size() < max_ports, "Too many conditions.");
                    m.all.push_back(line.condition());
                    require(key == "if" || std::holds_alternative<External>(m.all.back()),
                            "Use if for built-in conditions or when external for a predicate.");
                } else if (key == "do") {
                    require(m.actions.size() < max_ports, "Too many actions.");
                    m.actions.push_back(line.action());
                } else {
                    require(key == "end", "Expected if, when external, do or end.");
                    inside = false;
                }
            } else if (key == "rule") {
                require(p.milestones.size() < max_rules, "Too many rules.");
                auto& m = p.milestones.emplace_back();
                m.id = line.id<MilestoneId>();
                m.priority = line.number();
                m.delay = line.number();
                m.cooldown = line.number();
                require(bool(line.in >> std::quoted(m.label)), "Expected rule label.");
                inside = true;
            } else if (key == "player") {
                require(p.players.insert(line.id<PlayerId>()).second, "Duplicate player.");
            } else if (key == "entity") {
                require(p.entities.insert(line.id<EntityId>()).second, "Duplicate entity.");
            } else if (key == "region") {
                require(p.regions.insert(line.id<RegionId>()).second, "Duplicate region.");
            } else if (key == "signal") {
                const auto id = line.id<SignalId>();
                require(p.signals.emplace(id, line.flag()).second, "Duplicate signal.");
            } else if (key == "counter") {
                const auto id = line.id<CounterId>();
                require(p.counters.emplace(id, CounterDefinition{line.number(), line.number()}).second,
                        "Duplicate counter.");
            } else {
                throw std::invalid_argument("Unknown declaration.");
            }
            std::string extra;
            require(!(line.in >> extra), "Unexpected trailing data.");
        }
        require(header && !inside, "Incomplete rule source.");
    } catch (const std::invalid_argument& problem) {
        throw std::invalid_argument("Line " + std::to_string(line_number) + " " + problem.what());
    }
    validate(p);
    return p;
}

std::string serialize(const Program& program) {
    // Authored programs can be edited and saved without loading native code.
    validate(program);
    auto p = program;
    order_rules(p);
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "SWITCHYARD-RULES 1\n";
    for (auto id : p.players) out << "player " << id.value << '\n';
    for (auto id : p.entities) out << "entity " << id.value << '\n';
    for (auto id : p.regions) out << "region " << id.value << '\n';
    for (auto [id, value] : p.signals) out << "signal " << id.value << ' ' << value << '\n';
    for (auto [id, c] : p.counters) out << "counter " << id.value << ' ' << c.initial << ' ' << c.maximum << '\n';
    for (const auto& m : p.milestones) {
        out << "rule " << m.id.value << ' ' << m.priority << ' ' << m.delay << ' '
            << m.cooldown << ' ' << std::quoted(m.label) << '\n';
        for (const auto& test : m.all) {
            out << (std::holds_alternative<External>(test) ? "  when " : "  if ");
            std::visit(Cases{
                [&](Clock c) { out << "clock " << symbol(c.op) << ' ' << c.ticks; },
                [&](Counter c) { out << "counter " << c.id.value << ' ' << symbol(c.op) << ' ' << c.value; },
                [&](Signal c) { out << "signal " << c.id.value << ' ' << c.value; },
                [&](Owner c) { out << "owner " << c.region.value << ' ' << c.player.value << ' ' << c.expected; },
                [&](Occupancy c) { out << "occupancy " << c.region.value << ' ' << c.player.value
                                      << ' ' << symbol(c.op) << ' ' << c.count; },
                [&](Destroyed c) { out << "destroyed " << c.entity.value << ' ' << c.value; },
                [&](Blocked c) { out << "blocked " << c.region.value << ' ' << c.value; },
                [&](const External& c) {
                    out << "external " << c.id;
                    for (auto argument : c.args) out << ' ' << argument;
                }
            }, test);
            out << '\n';
        }
        for (const auto& action : m.actions) {
            out << "  do ";
            std::visit(Cases{
                [&](SetSignal a) { out << "signal " << a.id.value << ' ' << a.value; },
                [&](SetCounter a) { out << "set " << a.id.value << ' ' << a.value; },
                [&](AddCounter a) { out << "add " << a.id.value << ' ' << a.delta; },
                [&](SetBlocked a) { out << "block " << a.region.value << ' ' << a.value; },
                [&](Claim a) { out << "claim " << a.region.value << ' ' << a.player.value; },
                [&](Finish a) { out << "finish " << a.winner.value; }
            }, action);
            out << '\n';
        }
        out << "end\n";
    }
    auto text = out.str();
    require(text.size() <= source_limit, "Serialized rules exceed 1 MiB.");
    return text;
}

namespace examples {

std::string_view extraction() noexcept {
    return R"(SWITCHYARD-RULES 1
# Player 1 defends entity 1. Signals 1 and 2 are charger and pump power.
# Durations are ticks. This project runs at 20 ticks per second.
player 1
player 2
entity 1
region 1
signal 1 1
signal 2 1
counter 1 0 6000
rule 1 10 0 1 "Charge the train"
  if signal 1 1
  if counter 1 lt 6000
  do add 1 1
end
rule 2 20 400 1 "Flood low road"
  if signal 2 0
  if blocked 1 0
  do block 1 1
end
rule 3 20 200 1 "Drain low road"
  if signal 2 1
  if blocked 1 1
  do block 1 0
end
rule 4 30 0 0 "Locomotive destroyed"
  if destroyed 1 1
  do finish 2
end
rule 5 40 0 0 "Depart with full charge"
  if clock ge 10800
  if counter 1 ge 6000
  do finish 1
end
rule 6 50 0 0 "Missed departure"
  if clock ge 10800
  do finish 2
end
)";
}

std::string_view territory() noexcept {
    return R"(SWITCHYARD-RULES 1
# Capture after three uninterrupted seconds alone in region 1.
# Each uncontested second scores one point, beginning on capture.
player 1
player 2
region 1
counter 1 0 5
counter 2 0 5
rule 1 10 60 1 "Amber captures the relay"
  if owner 1 1 0
  if occupancy 1 1 ge 1
  if occupancy 1 2 eq 0
  do claim 1 1
end
rule 2 10 60 1 "Blue captures the relay"
  if owner 1 2 0
  if occupancy 1 2 ge 1
  if occupancy 1 1 eq 0
  do claim 1 2
end
rule 3 20 0 20 "Amber holds"
  if owner 1 1 1
  if occupancy 1 1 ge 1
  if occupancy 1 2 eq 0
  do add 1 1
end
rule 4 20 0 20 "Blue holds"
  if owner 1 2 1
  if occupancy 1 2 ge 1
  if occupancy 1 1 eq 0
  do add 2 1
end
rule 5 30 0 0 "Amber wins"
  if counter 1 ge 5
  do finish 1
end
rule 6 30 0 0 "Blue wins"
  if counter 2 ge 5
  do finish 2
end
rule 7 40 0 0 "Time expired"
  if clock ge 1800
  do finish 0
end
)";
}

} // namespace examples
} // namespace sy::rules
