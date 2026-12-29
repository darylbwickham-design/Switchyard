#pragma once

#include <compare>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// Game-independent objective interpreter. The host supplies facts after it
// resolves player orders and damage. No renderer, network, or world dependency.
namespace sy::rules {

template<class Tag> struct Id {
    std::uint32_t value{};
    friend constexpr auto operator<=>(Id, Id) = default;
};
using PlayerId = Id<struct PlayerTag>;
using EntityId = Id<struct EntityTag>;
using RegionId = Id<struct RegionTag>;
using SignalId = Id<struct SignalTag>;
using CounterId = Id<struct CounterTag>;
using MilestoneId = Id<struct MilestoneTag>;

enum class Compare { equal, less, at_least };
struct Clock { Compare op; int ticks; };
struct Counter { CounterId id; Compare op; int value; };
struct Signal { SignalId id; bool value; };
struct Owner { RegionId region; PlayerId player; bool expected{true}; };
struct Occupancy { RegionId region; PlayerId player; Compare op; int count; };
struct Destroyed { EntityId entity; bool value; };
struct Blocked { RegionId region; bool value; };
struct External { std::string id; std::vector<int> args; };
using Condition = std::variant<Clock, Counter, Signal, Owner, Occupancy, Destroyed, Blocked, External>;

struct SetSignal { SignalId id; bool value; };
struct SetCounter { CounterId id; int value; };
struct AddCounter { CounterId id; int delta; };
struct SetBlocked { RegionId region; bool value; };
struct Claim { RegionId region; PlayerId player; };
struct Finish { PlayerId winner; }; // player zero means draw
using Action = std::variant<SetSignal, SetCounter, AddCounter, SetBlocked, Claim, Finish>;

struct Milestone {
    MilestoneId id;
    int priority{};       // lower values run first, ties use stable milestone ID
    int delay{};          // consecutive true intervals before firing
    int cooldown{};       // zero means once per match, positive means repeat
    std::string label;
    std::vector<Condition> all;
    std::vector<Action> actions;
};
struct CounterDefinition { int initial; int maximum; };
struct Program {
    std::set<PlayerId> players;
    std::set<EntityId> entities;
    std::set<RegionId> regions;
    std::map<SignalId, bool> signals;
    std::map<CounterId, CounterDefinition> counters;
    std::vector<Milestone> milestones;
};

struct Inputs {
    // Signals, owners and destruction are changes. Occupancy is a complete
    // per-tick census. Missing cells count as zero. Zero owner means neutral.
    std::map<SignalId, bool> signals;
    std::map<RegionId, PlayerId> owners;
    std::set<EntityId> destroyed;
    std::map<std::pair<RegionId, PlayerId>, int> occupancy;
};
struct Progress {
    int held{}, ready_tick{}, firings{};
    friend bool operator==(const Progress&, const Progress&) = default;
};
struct Completion {
    PlayerId winner;
    MilestoneId source;
    int tick;
    friend bool operator==(const Completion&, const Completion&) = default;
};
struct State {
    int tick{};
    std::map<SignalId, bool> signals;
    std::map<CounterId, int> counters;
    std::map<RegionId, PlayerId> owners;
    std::set<RegionId> blocked;
    std::set<EntityId> destroyed;
    std::map<MilestoneId, Progress> progress;
    std::optional<Completion> completion;
    friend bool operator==(const State&, const State&) = default;
};
struct Effect {
    int tick;
    MilestoneId source;
    Action action;
};

// Pure synchronous query. False is an unmet condition. Throw on an unknown
// predicate or rejected arguments. References are valid only during the call.
using ExternalPredicate = std::function<bool(std::string_view, std::span<const int>, const State&)>;

// Throws std::invalid_argument with a line or milestone diagnostic on bad data.
Program parse(std::string_view source);
std::string serialize(const Program& program);

class Engine {
public:
    explicit Engine(Program program, ExternalPredicate external = {});
    const Program& program() const noexcept { return program_; }
    const State& state() const noexcept { return state_; }
    // Advance one completed interval. Each milestone runs at most once.
    // Earlier actions are visible to later milestones within this tick.
    // Invalid inputs are rejected before any state changes. Predicate errors
    // throw std::runtime_error and leave the last completed state untouched.
    std::vector<Effect> step(const Inputs& input = {});

private:
    Program program_;
    State state_;
    ExternalPredicate external_;
};

namespace examples {
std::string_view extraction() noexcept;
std::string_view territory() noexcept;
}

} // namespace sy::rules
