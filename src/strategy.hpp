#pragma once

#include "rules.hpp"

#include <deque>
#include <filesystem>
#include <iosfwd>
#include <span>

namespace sy::strategy {

using rules::PlayerId;
using rules::RegionId;
using rules::EntityId;
using rules::SignalId;
using TeamId = rules::Id<struct TeamTag>;
using ResourceId = rules::Id<struct ResourceTag>;
using PrototypeId = rules::Id<struct PrototypeTag>;
using NodeId = rules::Id<struct NodeTag>;
using Inventory = std::map<ResourceId, int>;
inline constexpr unsigned strategy_version = 1;

struct Resource { std::string name; int capacity{}; };
struct Player { std::string name; TeamId team; Inventory starting_stock; };
struct Region { std::string name; PlayerId owner; int capture_ticks{}; };
struct Deposit {
    RegionId region;
    ResourceId resource;
    int remaining{};
    friend bool operator==(const Deposit&, const Deposit&) = default;
};
struct Prototype {
    std::string name;
    int build_ticks{};
    int travel_ticks{}; // zero denotes a structure
    int harvest_ticks{};
    bool can_capture{};
    Inventory cost;
    Inventory yields;  // resource -> units delivered per harvest cycle
    std::set<PrototypeId> recipes;
};
struct Placement { PlayerId owner; PrototypeId prototype; RegionId region; };
struct StockGate { PlayerId player; ResourceId resource; int at_least{}; };
struct Order;

struct Definition {
    unsigned version{strategy_version};
    std::string name;
    std::map<ResourceId, Resource> resources;
    std::map<PlayerId, Player> players;
    std::map<RegionId, Region> regions;
    std::map<PrototypeId, Prototype> prototypes;
    std::map<NodeId, Deposit> nodes;
    std::map<EntityId, Placement> placements;
    std::map<SignalId, StockGate> gates;
    int test_ticks{2400};
    std::vector<Order> scripted_orders;
    rules::Program objectives;
};

// Validation and parsing reject malformed definitions with std::invalid_argument.
void validate(const Definition& definition);
Definition parse_definition(std::string_view source);
std::string serialize_definition(const Definition& definition);

struct Produce { EntityId actor; PrototypeId product; friend bool operator==(Produce, Produce) = default; };
struct Cancel { EntityId actor; friend bool operator==(Cancel, Cancel) = default; };
struct Collect { EntityId actor; NodeId node; friend bool operator==(Collect, Collect) = default; };
struct Dispatch { EntityId actor; RegionId region; friend bool operator==(Dispatch, Dispatch) = default; };
struct Capture { EntityId actor; friend bool operator==(Capture, Capture) = default; };
struct Stop { EntityId actor; friend bool operator==(Stop, Stop) = default; };
using Command = std::variant<Produce, Cancel, Collect, Dispatch, Capture, Stop>;
struct OrderKey {
    int tick{}; // completion tick of the interval, starting at one
    PlayerId issuer;
    std::uint32_t sequence{};
    friend auto operator<=>(const OrderKey&, const OrderKey&) = default;
};
struct Order { OrderKey when; Command command; };

struct Job {
    PrototypeId product;
    int remaining{};
    friend bool operator==(Job, Job) = default;
};
struct Asset {
    PlayerId owner;
    PrototypeId prototype;
    RegionId region;
    RegionId destination;
    int travel_remaining{};
    NodeId collecting;
    int harvest_remaining{};
    bool capturing{};
    std::deque<Job> queue;
    friend bool operator==(const Asset&, const Asset&) = default;
};
struct Control {
    PlayerId owner;
    PlayerId claimant;
    int held{};
    bool contested{};
    friend bool operator==(const Control&, const Control&) = default;
};
struct Snapshot {
    unsigned version{strategy_version};
    int tick{};
    std::uint32_t next_id{1};
    std::map<PlayerId, Inventory> inventories;
    std::map<EntityId, Asset> assets;
    std::map<NodeId, Deposit> nodes;
    std::map<RegionId, Control> regions;
    std::map<OrderKey, Command> pending;
    rules::State objectives;
    friend bool operator==(const Snapshot&, const Snapshot&) = default;
};
enum class EventKind { produced, delivered, arrived, captured, destroyed };
struct Event {
    EventKind kind{};
    PlayerId player;
    EntityId actor; // new ID for a produced asset
    RegionId region;
    ResourceId resource;
    int quantity{};
    friend bool operator==(const Event&, const Event&) = default;
};
struct Report {
    std::map<OrderKey, std::string> rejected;
    std::vector<Event> events;
    std::vector<rules::Effect> effects;
};

class StrategyWorld {
public:
    explicit StrategyWorld(Definition definition);
    const Definition& definition() const noexcept { return definition_; }
    const Snapshot& snapshot() const noexcept { return state_; }
    const rules::State& objectives() const noexcept { return state_.objectives; }
    // Enqueue only. Funds, ownership and targets are rechecked at execution.
    bool submit(Order order, std::string& error);
    // Host damage is resolved first. No pathfinding, rendering or wall clock.
    Report step(std::span<const EntityId> destroyed = {});

private:
    Definition definition_;
    Snapshot state_;
    rules::Engine evaluator_;
    bool allied(PlayerId a, PlayerId b) const;
    std::string execute(PlayerId issuer, const Command& command);
    void work(Report& report);
    void control(Report& report);
    void evaluate(Report& report);
};

Definition iron_basin();
std::vector<Order> iron_basin_orders();
bool run_iron_basin(std::ostream& out, std::string& error);
bool load_strategy_file(const std::filesystem::path& file, Definition& p, std::string& error);
bool run_file(const std::filesystem::path& file, std::ostream& out, std::string& error);

} // namespace sy::strategy
