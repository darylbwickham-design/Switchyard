#pragma once

#include "cell.hpp"
#include <array>
#include <cstdint>
#include <deque>
#include <iosfwd>
#include <memory>
#include <string>
#include <vector>

namespace sy {
struct Project;
namespace rts {

enum class Role { headquarters, generator, refinery, factory, harvester, fighter, turret };
enum class Command { move, attack, harvest, stop, build, train, cancel };
enum class Result { playing, victory, defeat, draw };
using Id = std::uint32_t;
constexpr int human = 0, computer = 1;
constexpr int max_types = 256, max_starts = 512, max_deposits = 1024;

struct Type {
    Id id{};
    std::string name;
    Role role{};
    int cost{}, ticks{}, hp{}, speed{}, range{}, damage{}, cooldown{};
    int power{}; // Positive supplies power, negative consumes it.
    int faction{-1}; // -1 shared, 0 player, 1 AI.
    Id producer{}; // Mobile types reference a factory. Buildings use zero.
    Id prerequisite{}; // Optional additional required building type.
    std::uint32_t art{}, behavior{};
    bool operator==(const Type&) const = default;
};
inline bool mobile(Role role) { return role == Role::fighter || role == Role::harvester; }
struct Faction {
    std::string name;
    int credits{};
    bool operator==(const Faction&) const = default;
};
struct Start {
    int side{};
    Id type{};
    Cell cell{};
    bool operator==(const Start&) const = default;
};
struct Deposit {
    Cell cell{};
    int amount{};
    bool operator==(const Deposit&) const = default;
};
struct Goal {
    int kind{}; // 0 headquarters, 1 hold, 2 collect, 3 extract, 4 survive, 5 destroy.
    Cell center{};
    int radius{3}, amount{400}, deadline{};
    Id type{};
    bool operator==(const Goal&) const = default;
};
struct Definition {
    std::array<Faction, 2> factions;
    std::vector<Type> types;
    std::vector<Start> starts;
    std::vector<Deposit> deposits;
    bool fog{true};
    int build_radius{7};
    int attack_group{3};
    Goal goal{};
    bool duel{};
    bool operator==(const Definition&) const = default;
};
const Type* find_type(const Definition&, Id);
const char* role_name(Role);
Definition defaults(const Project&); // Editable roster and two starts on suitable terrain.
bool validate(const Project&, const Definition&, std::string& error);
bool read(std::istream&, Definition&, std::string& error);
void write(std::ostream&, const Definition&);

struct Order {
    Command command{};
    Id actor{}; // Unit or factory, zero when building.
    Cell cell{}; // Destination, deposit or building site.
    Id target{}; // Attack target or type ID for build/train.
};
struct Entity {
    Id id{}, type{};
    int side{};
    Cell cell{};
    int hp{}, facing{}, cargo{}, construction{}; // Construction ticks remaining.
    std::deque<Id> queue;
    int production{}; // Front item ticks remaining.
    Command action{Command::stop};
    Cell destination{};
    Id target{};
    int x256{}, y256{};
    int shield{}, burn{}, slowed{}, disabled{};
    bool concealed{};
};
struct Shot { Id actor{}, target{}; Cell from{}, to{}; int side{}; };
struct Economy {
    int credits{}, supply{}, demand{}, harvested{}, produced{}, built{};
};
struct State {
    int tick{};
    Result result{Result::playing};
    std::array<Economy,2> sides;
    std::vector<Entity> entities;
    std::vector<Deposit> deposits;
    std::array<std::vector<std::uint8_t>,2> visibility; // 0 unseen, 1 explored, 2 visible.
    std::vector<Shot> shots;
    int progress{};
};
void update_goal(const Project&, const Definition&, State&);
std::uint32_t scenario_hash(const Definition&);
class World {
public:
    World(const Project&, const Definition&);
    ~World();
    const State& state() const;
    bool can_issue(int side, const Order&, std::string& reason) const;
    bool issue(int side, const Order&, std::string& reason);
    void step();
    std::uint32_t checksum() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace rts
} // namespace sy
