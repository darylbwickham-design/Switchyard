#include "rts.hpp"
#include "rts_behaviors.hpp"
#include "model.hpp"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <limits>
#include <optional>
#include <queue>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace sy::rts {
namespace {

constexpr int capacity = 100;
constexpr int load_ticks = 30;
constexpr int max_faction_entities = 512;
constexpr std::size_t max_jobs = 8;
constexpr Cell directions[]{{1,0},{1,1},{0,1},{-1,1},{-1,0},{-1,-1},{0,-1},{1,-1}};

int distance2(Cell a, Cell b) {
    const int x = a.x - b.x, y = a.y - b.y;
    return x*x + y*y;
}

int facing(Cell a, Cell b) {
    const int x = b.x - a.x, y = b.y - a.y;
    if (2 * std::abs(y) < std::abs(x)) return x > 0 ? 0 : 4;
    if (2 * std::abs(x) < std::abs(y)) return y > 0 ? 2 : 6;
    if (x > 0) return y > 0 ? 1 : 7;
    return y > 0 ? 3 : 5;
}

bool permitted(const Type& type, int side) {
    return type.faction < 0 || type.faction == side;
}

// Per-actor simulation details. The public entity stores render coordinates,
// actionable targets and progress. Reservations are always one edge long.
struct Motion {
    std::optional<Cell> transit;
    int retry{}, cooldown{}, loading{};
    Id unloading{};
    bool returning{};
    int revealed{}, quiet{}, burn_damage{}, vengeance{};
    Id attacker{};
    bool haste{}, industry{}, barrier{}, retaliating{};
};

struct SearchCell {
    unsigned stamp{};
    int distance{};
    Cell first{};
};

struct Digest {
    std::uint32_t value{2166136261u};
    void put(std::uint32_t word) {
        for (int shift = 0; shift < 32; shift += 8)
            value = (value ^ ((word >> shift) & 255u)) * 16777619u;
    }
    void put(Cell cell) { put(cell.x); put(cell.y); }
};

} // namespace

struct World::Impl {
    Project map;
    Definition def;
    State f;
    std::vector<Motion> motion;
    std::vector<Id> occupied;
    std::vector<Id> airborne;
    std::vector<int> resource;
    std::vector<SearchCell> search;
    unsigned stamp{};
    Id next_id{1};
    std::array<bool, 2> dirty{true, true};
    std::array<int, 2> count{};
    bool attacking{};
    bool enhanced{};
    std::uint32_t project_hash{};

    Impl(const Project& source, const Definition& rules) : map(source), def(rules) {
        std::string error;
        if (map.width < 1 || map.height < 1 || map.width > max_map_size || map.height > max_map_size ||
            map.terrain.size() != static_cast<std::size_t>(map.width * map.height))
            throw std::invalid_argument("Invalid terrain dimensions for a base-building match.");
        if (!validate(map, def, error)) throw std::invalid_argument(error);
        occupied.resize(map.terrain.size());
        airborne.resize(map.terrain.size());
        enhanced = std::ranges::any_of(def.types, [](const Type& t) { return t.behavior != 0; });
        resource.assign(map.terrain.size(), -1);
        search.resize(map.terrain.size());
        f.deposits = def.deposits;
        for (std::size_t i = 0; i < f.deposits.size(); ++i)
            resource[map.index(f.deposits[i].cell)] = static_cast<int>(i);
        for (int side : {human, computer}) {
            f.sides[side].credits = def.factions[side].credits;
            f.visibility[side].assign(map.terrain.size(), def.fog ? 0 : 2);
        }
        for (const auto& start : def.starts) spawn(start.side, type(start.type), start.cell, false);
        power();
        sight();
        if (enhanced) concealment();
        Digest hash;
        hash.put(map.width); hash.put(map.height);
        for (const auto& cell : map.terrain) {
            hash.put(static_cast<unsigned>(cell.tile)); hash.put(cell.elevation);
        }
        hash.put(def.build_radius); hash.put(def.attack_group); hash.put(def.fog);
        if (const auto extra = scenario_hash(def)) hash.put(extra);
        for (const auto& t : def.types) {
            hash.put(t.id); hash.put(static_cast<unsigned>(t.role)); hash.put(t.faction);
            hash.put(t.cost); hash.put(t.ticks); hash.put(t.hp); hash.put(t.speed);
            hash.put(t.range); hash.put(t.damage); hash.put(t.cooldown);
            hash.put(t.power); hash.put(t.producer); hash.put(t.prerequisite);
            if (enhanced) hash.put(t.behavior);
        }
        project_hash = hash.value;
    }

    const Type& type(Id id) const { return *find_type(def, id); }
    const Entity* entity(Id id) const {
        const auto it = std::ranges::lower_bound(f.entities, id, {}, &Entity::id);
        return it != f.entities.end() && it->id == id ? &*it : nullptr;
    }
    bool has(int side, Id id) const {
        return !id || std::ranges::any_of(f.entities, [=](const Entity& e) {
            return e.side == side && e.type == id && !e.construction;
        });
    }
    bool visible(int side, Cell c) const { return f.visibility[side][map.index(c)] == 2; }
    bool seen(int side, const Entity& e) const {
        return side == e.side || (!e.concealed && visible(side,e.cell));
    }
    Behavior kit(const Entity& e) const { return behavior(type(e.type).behavior); }
    bool land(Cell c) const { return map.contains(c) && map.terrain[map.index(c)].tile != Tile::water; }
    int node(Cell cell) const { return resource[map.index(cell)]; }
    bool passable(Cell c, Travel mode) const {
        if (!map.contains(c)) return false;
        if (mode == Travel::land) return land(c);
        return mode != Travel::naval || !land(c);
    }
    Id& occupancy(Cell c, Travel mode) {
        return (mode == Travel::air ? airborne : occupied)[map.index(c)];
    }
    bool clear(Cell c, Travel mode = Travel::land) const {
        if (!passable(c,mode)) return false;
        if (mode == Travel::air) return !airborne[map.index(c)];
        return !occupied[map.index(c)] && node(c) == -1;
    }
    bool level(Cell a, Cell b) const {
        return std::abs(map.terrain[map.index(a)].elevation - map.terrain[map.index(b)].elevation) <= 1;
    }
    bool legal_step(Cell from, Cell to, Travel mode = Travel::land) const {
        if (mode == Travel::air) return clear(to,mode);
        const auto open = [&](Cell cell) {
            return clear(cell,mode) && (mode == Travel::naval ||
                (mode == Travel::amphibious && (!land(from) || !land(cell))) || level(from,cell));
        };
        return open(to) && (from.x == to.x || from.y == to.y ||
                             (open({from.x, to.y}) && open({to.x, from.y})));
    }
    bool active(const Entity& e) const {
        const auto& team = f.sides[e.side];
        return !e.construction && !e.disabled && (type(e.type).power >= 0 || team.supply >= team.demand);
    }
    void power() {
        for (auto& team : f.sides) team.supply = team.demand = 0;
        for (const auto& e : f.entities) {
            if (e.construction) continue;
            const int value = type(e.type).power;
            if (value > 0) f.sides[e.side].supply += value;
            else f.sides[e.side].demand -= value;
        }
    }
    static int initial_hp(const Type& t) { return std::max(1, t.hp / 4); }
    void spawn(int side, const Type& t, Cell c, bool site) {
        Entity e{};
        e.id = next_id++;
        e.type = t.id;
        e.side = side;
        e.cell = e.destination = c;
        e.x256 = c.x * 256;
        e.y256 = c.y * 256;
        e.facing = side == human ? 0 : 4;
        e.hp = site ? initial_hp(t) : t.hp;
        e.construction = site ? t.ticks : 0;
        const auto profile = behavior(t.behavior);
        if (!site && profile.support == Support::shield) e.shield = std::max(1,t.hp/2);
        occupancy(c,profile.travel) = e.id;
        f.entities.push_back(std::move(e));
        motion.emplace_back();
        ++count[side];
        dirty[side] = true;
    }
    void remove_dead() {
        std::size_t live = 0;
        for (std::size_t i = 0; i < f.entities.size(); ++i) {
            auto& e = f.entities[i];
            if (!e.hp) {
                const auto mode = kit(e).travel;
                occupancy(e.cell,mode) = 0;
                if (motion[i].transit) occupancy(*motion[i].transit,mode) = 0;
                --count[e.side];
                dirty[e.side] = true;
                continue;
            }
            if (i != live) {
                f.entities[live] = std::move(e);
                motion[live] = motion[i];
            }
            ++live;
        }
        if (live != f.entities.size()) {
            f.entities.resize(live);
            motion.resize(live);
            power();
        }
    }

    // Exploration persists. Current sight is rebuilt at cell boundaries,
    // after casualties, and when a construction site becomes operational.
    void sight() {
        for (int side : {human, computer}) {
            if (!dirty[side] || !def.fog) continue;
            dirty[side] = false;
            auto& visibility = f.visibility[side];
            for (auto& value : visibility) if (value == 2) value = 1;
            for (const auto& e : f.entities) {
                if (e.side != side) continue;
                const auto& t = type(e.type);
                const int range = e.construction ? 1 : std::max(8, t.range + 2)
                    + (kit(e).support == Support::detector && active(e) ? 4 : 0);
                for (int y = std::max(0, e.cell.y-range); y <= std::min(map.height-1, e.cell.y+range); ++y)
                    for (int x = std::max(0, e.cell.x-range); x <= std::min(map.width-1, e.cell.x+range); ++x)
                        if (distance2(e.cell, {x,y}) <= range*range) visibility[map.index({x,y})] = 2;
            }
        }
    }

    bool can_issue(int side, const Order& o, std::string& why) const {
        why.clear();
        const auto fail = [&](const char* reason) { why = reason; return false; };
        if (f.result != Result::playing) return fail("Match has ended.");
        if (side != human && side != computer) return fail("Unknown commander.");
        const Entity* actor = entity(o.actor);
        if (o.command != Command::build && (!actor || actor->side != side))
            return fail("Select an asset you control.");
        if (o.command == Command::cancel) {
            if (actor->construction || !actor->queue.empty()) return true;
            return fail("There is no construction or production to cancel.");
        }
        if (o.command != Command::build && actor->construction) return fail("Construction is unfinished.");
        if (o.command == Command::build || o.command == Command::train) {
            const auto* t = find_type(def, o.target);
            if (!t || !permitted(*t, side)) return fail("That type is unavailable to your faction.");
            if (next_id == std::numeric_limits<Id>::max()) return fail("Entity ID limit reached.");
            if (!has(side, t->prerequisite)) {
                why = "Requires " + type(t->prerequisite).name + ".";
                return false;
            }
            if (f.sides[side].credits < t->cost) return fail("Insufficient credits.");
            if (count[side] >= max_faction_entities) return fail("Faction limit of 512 assets reached.");
            if (o.command == Command::train) {
                if (!mobile(t->role) || t->producer != actor->type || type(actor->type).role != Role::factory)
                    return fail("Select the matching factory.");
                if (is_naval(t->behavior) && std::ranges::none_of(directions,[&](Cell d) {
                    return (!d.x || !d.y) && passable({actor->cell.x+d.x,actor->cell.y+d.y},Travel::naval);
                })) return fail("Select a factory next to water to launch a vessel.");
                if (actor->queue.size() >= max_jobs) return fail("The build queue is full.");
                return true;
            }
            if (o.actor || mobile(t->role) || t->role == Role::headquarters)
                return fail("Choose a buildable structure.");
            if (!map.contains(o.cell) || !visible(side, o.cell)) return fail("Scout this site first.");
            if (!clear(o.cell)) return fail("Choose open land clear of units and deposits.");
            for (const auto& e : f.entities)
                if (e.side == side && !e.construction && !mobile(type(e.type).role) &&
                    distance2(e.cell, o.cell) <= def.build_radius * def.build_radius) return true;
            return fail("Choose a site closer to a completed building.");
        }
        const auto& t = type(actor->type);
        if (o.command == Command::attack) {
            if (!t.damage) return fail("This asset has no weapon.");
            const auto* target = entity(o.target);
            if (!target || target->side == side || !seen(side,*target))
                return fail("Choose a visible enemy.");
            if (!mobile(t.role) && distance2(actor->cell, target->cell) > t.range*t.range)
                return fail("Target out of range.");
            return true;
        }
        if (o.command == Command::stop) return true;
        if (!mobile(t.role)) return fail("Select a mobile unit.");
        if (o.command == Command::move) {
            const auto mode = behavior(t.behavior).travel;
            if (!passable(o.cell,mode)) return fail(mode == Travel::naval ? "Select open water." : "Select reachable terrain.");
            const auto& slots = mode == Travel::air ? airborne : occupied;
            if (visible(side, o.cell) && !clear(o.cell,mode) && slots[map.index(o.cell)] != actor->id)
                return fail("Destination is occupied.");
            return true;
        }
        if (o.command != Command::harvest) return fail("Unknown order.");
        if (t.role != Role::harvester) return fail("Select a harvester.");
        if (!map.contains(o.cell) || !f.visibility[side][map.index(o.cell)] || node(o.cell) < 0)
            return fail("Select a discovered ore deposit.");
        return true;
    }

    void command(Entity& e, const Order& o) {
        auto& brain = motion[static_cast<std::size_t>(&e - f.entities.data())];
        brain.retaliating = false;
        e.action = o.command;
        e.target = o.command == Command::attack ? o.target : 0;
        e.destination = e.target ? entity(e.target)->cell : o.command == Command::stop ? e.cell : o.cell;
        brain.returning = e.cargo > 0;
        brain.unloading = 0;
        brain.loading = brain.retry = 0;
    }

    bool issue(int side, const Order& o, std::string& why) {
        if (!can_issue(side, o, why)) return false;
        auto& team = f.sides[side];
        if (o.command == Command::build) {
            const auto& t = type(o.target);
            team.credits -= t.cost;
            spawn(side, t, o.cell, true);
            sight();
            return true;
        }
        auto& e = f.entities[static_cast<std::size_t>(entity(o.actor) - f.entities.data())];
        if (o.command == Command::train) {
            const auto& t = type(o.target);
            team.credits -= t.cost;
            if (e.queue.empty()) e.production = t.ticks;
            e.queue.push_back(t.id);
        } else if (o.command == Command::cancel) {
            if (e.construction) {
                team.credits += type(e.type).cost;
                e.hp = 0;
                remove_dead();
                sight();
            } else {
                team.credits += type(e.queue.back()).cost;
                e.queue.pop_back();
                if (e.queue.empty()) e.production = 0;
            }
        } else command(e, o);
        return true;
    }

    void production() {
        // All construction finishes before factories draw power. A factory
        // can only place a product onto an adjacent, traversable exit.
        bool changed = false;
        for (auto& e : f.entities) {
            if (!e.construction) continue;
            const auto& t = type(e.type);
            const auto gain = [&](int remaining) {
                return (t.hp - initial_hp(t)) * (t.ticks - remaining) / t.ticks;
            };
            e.hp += gain(e.construction - 1) - gain(e.construction);
            if (--e.construction) continue;
            if (kit(e).support == Support::shield) e.shield = std::max(1,t.hp/2);
            auto& built = f.sides[e.side].built;
            if (built < std::numeric_limits<int>::max()) ++built;
            dirty[e.side] = changed = true;
        }
        if (changed) power();
        const auto initial = f.entities.size();
        for (std::size_t i = 0; i < initial; ++i) {
            auto& e = f.entities[i];
            if (e.queue.empty() || !active(e)) continue;
            const int rate = motion[i].industry ? 2 : 1;
            if (e.production > rate) { e.production -= rate; continue; }
            e.production = 1;
            if (count[e.side] == max_faction_entities || next_id == std::numeric_limits<Id>::max()) continue;
            const auto& t = type(e.queue.front());
            for (int k = 0; k < 8; ++k) {
                const auto d = directions[(4 * e.side + 2 * k + (k >= 4)) % 8];
                const Cell exit{e.cell.x + d.x, e.cell.y + d.y};
                if (!legal_step(e.cell, exit,behavior(t.behavior).travel)) continue;
                e.queue.pop_front();
                e.production = e.queue.empty() ? 0 : type(e.queue.front()).ticks;
                auto& produced = f.sides[e.side].produced;
                if (produced < std::numeric_limits<int>::max()) ++produced;
                spawn(e.side, t, exit, false);
                changed = true;
                break;
            }
        }
        if (changed) power();
    }

    // Buildings and high intervening ridges absorb direct fire. Water and
    // other vehicles do not. Both aiming and firing use the same test.
    bool line_of_fire(Cell a, Cell b) const {
        const int height = 1 + std::max(map.terrain[map.index(a)].elevation, map.terrain[map.index(b)].elevation);
        const int dx = std::abs(b.x - a.x), dy = std::abs(b.y - a.y);
        const int sx = a.x < b.x ? 1 : -1, sy = a.y < b.y ? 1 : -1;
        int error = dx - dy;
        while (a != b) {
            const int twice = 2 * error;
            if (twice > -dy) { error -= dy; a.x += sx; }
            if (twice < dx) { error += dx; a.y += sy; }
            if (a == b) break;
            if (map.terrain[map.index(a)].elevation > height) return false;
            const Id id = occupied[map.index(a)];
            if (id && !mobile(type(entity(id)->type).role)) return false;
        }
        return true;
    }

    bool arrived(Cell from, Cell goal, int range, Command action, Behavior spec = {}) const {
        if (action == Command::harvest)
            return distance2(from, goal) <= 2 && (spec.travel != Travel::land || level(from, goal));
        if (distance2(from, goal) > range * range) return false;
        return action != Command::attack || spec.travel == Travel::air ||
               spec.weapon == Weapon::mortar || line_of_fire(from, goal);
    }

    // Stable A* tie breaks: prefer more progress, then row-major index.
    // A stamp discards previous search data without clearing the whole grid.
    std::optional<Cell> route(const Entity& e, Cell goal, int range) {
        const auto spec = kit(e);
        if (++stamp == 0) {
            for (auto& cell : search) cell.stamp = 0;
            ++stamp;
        }
        using Item = std::tuple<int,int,int>;
        std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
        const auto estimate = [&](Cell c) {
            const int dx = std::max(0, std::abs(c.x-goal.x)-range);
            const int dy = std::max(0, std::abs(c.y-goal.y)-range);
            return 10 * std::max(dx,dy) + 4 * std::min(dx,dy);
        };
        const auto start = static_cast<int>(map.index(e.cell));
        search[start] = {stamp, 0, e.cell};
        open.emplace(estimate(e.cell), 0, start);
        while (!open.empty()) {
            const auto [score, negative_cost, at] = open.top();
            open.pop();
            const auto& current = search[at];
            if (current.distance != -negative_cost) continue;
            const Cell cell{at % map.width, at / map.width};
            if (arrived(cell, goal, range, e.action,spec)) return current.first;
            for (auto d : directions) {
                const Cell next{cell.x + d.x, cell.y + d.y};
                if (!legal_step(cell, next,spec.travel)) continue;
                const auto slot = map.index(next);
                const int cost = current.distance + (d.x && d.y ? 14 : 10);
                auto& record = search[slot];
                if (record.stamp == stamp && record.distance <= cost) continue;
                record = {stamp, cost, at == start ? next : current.first};
                open.emplace(cost + estimate(next), -cost, static_cast<int>(slot));
            }
        }
        return {};
    }

    const Deposit* nearest_ore(const Entity& e) const {
        const Deposit* result = nullptr;
        int best = std::numeric_limits<int>::max();
        for (const auto& ore : f.deposits) {
            if (!ore.amount || !f.visibility[e.side][map.index(ore.cell)]) continue;
            const int d = distance2(e.cell, ore.cell);
            if (d < best) { best = d; result = &ore; }
        }
        return result;
    }

    // A failed search has already visited the whole reachable component.
    // Reuse its distances to choose a reachable alternative on this bank,
    // avoiding another flood of the map for every nearby mill or field.
    void redirect_worker(Entity& e, Motion& brain) const {
        int best = std::numeric_limits<int>::max();
        const auto consider = [&](Cell cell, Id store) {
            for (auto d : directions) {
                const Cell edge{cell.x+d.x, cell.y+d.y};
                if (!map.contains(edge) || (kit(e).travel == Travel::land && !level(edge,cell))) continue;
                const auto& seen = search[map.index(edge)];
                if (seen.stamp != stamp || seen.distance >= best) continue;
                best = seen.distance;
                if (store) brain.unloading = store;
                else { e.destination = cell; brain.loading = 0; }
            }
        };
        if (brain.returning) {
            for (const auto& store : f.entities) {
                if (store.side != e.side || store.construction) continue;
                const auto role = type(store.type).role;
                if (role == Role::refinery || role == Role::headquarters) consider(store.cell,store.id);
            }
        } else {
            for (const auto& ore : f.deposits)
                if (ore.amount && f.visibility[e.side][map.index(ore.cell)]) consider(ore.cell,0);
        }
        if (best != std::numeric_limits<int>::max()) brain.retry = 0;
    }

    // Retain the resource field while returning cargo. If the field runs out,
    // the worker finishes its delivery and switches to another discovered one.
    bool harvest(Entity& e, Motion& brain, Cell& goal) {
        if (brain.returning) {
            const auto* store = entity(brain.unloading);
            if (!store) {
                int best = std::numeric_limits<int>::max();
                for (const auto& base : f.entities) {
                    if (base.side != e.side || base.construction) continue;
                    const auto role = type(base.type).role;
                    if (role != Role::refinery && role != Role::headquarters) continue;
                    const int d = distance2(e.cell, base.cell);
                    if (d < best) { best = d; store = &base; }
                }
            }
            if (!store) return false;
            brain.unloading = store->id;
            goal = store->cell;
            if (!arrived(e.cell, goal, 1, Command::harvest,kit(e))) return true;
            auto& team = f.sides[e.side];
            team.harvested += e.cargo;
            team.credits += e.cargo;
            e.cargo = 0;
            brain.unloading = 0;
            brain.returning = false;
            return false;
        }
        if (node(e.destination) == -1) {
            brain.loading = 0;
            if (e.cargo) { brain.returning = true; return false; }
            const auto* next = nearest_ore(e);
            if (!next) { e.action = Command::stop; return false; }
            e.destination = next->cell;
        }
        goal = e.destination;
        if (!arrived(e.cell, goal, 1, Command::harvest,kit(e))) return true;
        e.facing = facing(e.cell, goal);
        brain.loading += brain.industry ? 2 : 1;
        if (brain.loading < load_ticks) return false;
        brain.loading = 0;
        auto& ore = f.deposits[node(goal)];
        const int amount = std::min(capacity - e.cargo, ore.amount);
        ore.amount -= amount;
        e.cargo += amount;
        if (!ore.amount) resource[map.index(goal)] = -1;
        brain.returning = true;
        return false;
    }

    void concealment() {
        for (std::size_t i = 0; i < f.entities.size(); ++i) {
            auto& e = f.entities[i];
            if (kit(e).support != Support::cloak) continue;
            e.concealed = !motion[i].revealed && active(e);
            if (!e.concealed) continue;
            for (const auto& enemy : f.entities) {
                if (enemy.side == e.side || enemy.construction) continue;
                const int d = distance2(e.cell,enemy.cell);
                if (d <= 4 || (d <= 100 && kit(enemy).support == Support::detector && active(enemy))) {
                    e.concealed = false;
                    break;
                }
            }
        }
    }

    void support() {
        const bool pulse = f.tick % ticks_per_second == 0;
        for (std::size_t i=0; i<motion.size(); ++i) {
            auto& m = motion[i];
            m.haste = m.industry = m.barrier = false;
            if (m.revealed) --m.revealed;
            if (m.quiet < 60) ++m.quiet;
            if (m.vengeance && !--m.vengeance) {
                m.attacker = 0;
                if (m.retaliating) command(f.entities[i],{Command::stop,f.entities[i].id});
            }
        }
        // Auras of the same kind never multiply. Repair beams each choose
        // the lowest hull percentage currently in range, ties by stable ID.
        for (const auto& source : f.entities) {
            const auto mode = kit(source).support;
            if (!active(source) || (mode != Support::haste && mode != Support::industry &&
                mode != Support::barrier && !(pulse && (mode == Support::repair || mode == Support::cleanse)))) continue;
            Entity* patient = nullptr;
            for (std::size_t j = 0; j < f.entities.size(); ++j) {
                auto& target = f.entities[j];
                if (target.side != source.side || target.construction || distance2(target.cell,source.cell) > 16) continue;
                auto& m = motion[j];
                if (mode == Support::haste) m.haste = true;
                else if (mode == Support::industry) m.industry = true;
                else if (mode == Support::barrier) m.barrier = true;
                else if (mode == Support::cleanse) {
                    if (target.disabled) dirty[target.side] = true;
                    target.burn = target.slowed = target.disabled = m.burn_damage = 0;
                } else if (target.id != source.id && target.hp < type(target.type).hp &&
                           (!patient || target.hp * type(patient->type).hp < patient->hp * type(target.type).hp))
                    patient = &target;
            }
            if (patient) {
                const int limit = type(patient->type).hp;
                patient->hp = std::min(limit,patient->hp + std::max(1,limit/20));
            }
        }
        for (std::size_t i = 0; i < f.entities.size(); ++i) {
            auto& e = f.entities[i];
            if (e.construction) continue;
            const auto& m = motion[i];
            const int hp = type(e.type).hp;
            const auto mode = kit(e).support;
            if (pulse && mode == Support::regenerate && m.quiet >= 40 && active(e))
                e.hp = std::min(hp,e.hp + std::max(1,hp/25));
            const int own = mode == Support::shield ? std::max(1,hp/2) : 0;
            const int maximum = own + (m.barrier ? std::max(1,hp/4) : 0);
            if (m.barrier && m.quiet >= 60 && pulse) e.shield = maximum;
            else if (m.barrier && f.tick == 1) e.shield = maximum;
            else if (pulse && m.quiet >= 60 && active(e)) e.shield += std::max(1,hp/10);
            e.shield = std::min(e.shield,maximum);
        }
    }

    // Lower scores win. Ordinary fire resolves ties by distance, then ID.
    int target_score(Priority preference, const Entity& target) const {
        if (preference == Priority::nearest) return 0;
        const auto& t = type(target.type);
        switch (preference) {
        case Priority::wounded: return target.hp * 10000 / t.hp;
        case Priority::danger: return -(t.damage * 10000 / std::max(1,t.cooldown));
        case Priority::structures: return mobile(t.role);
        case Priority::workers: return t.role == Role::harvester ? 0 : t.role == Role::refinery ? 1 : 2;
        case Priority::aircraft: return !is_air(t.behavior);
        case Priority::armor: return -t.hp;
        default: return 0;
        }
    }

    void react(Entity& e, Motion& m, const Type& t, Behavior spec) {
        if (m.transit || e.action == Command::move || e.action == Command::harvest || !t.damage) return;
        switch (spec.stance) {
        case Stance::withdraw: {
            if (e.hp*3 >= t.hp) return;
            const Entity* refuge = nullptr;
            for (const auto& base : f.entities)
                if (base.side == e.side && type(base.type).role == Role::headquarters &&
                    (!refuge || distance2(e.cell,base.cell) < distance2(e.cell,refuge->cell))) refuge = &base;
            if (refuge) command(e,{Command::move,e.id,refuge->cell});
            return;
        }
        case Stance::retaliate: {
            if (e.action == Command::attack && !m.retaliating) return;
            const auto* attacker = entity(m.attacker);
            if (attacker && seen(e.side,*attacker) && e.target != attacker->id) {
                command(e,{Command::attack,e.id,{},attacker->id});
                m.retaliating = true;
            }
            return;
        }
        case Stance::hunt:
            if (e.action != Command::stop) return;
            break;
        case Stance::kite:
            if (m.cooldown <= 1) return;
            break;
        default: return;
        }
        const bool hunt = spec.stance == Stance::hunt;
        const int reach = hunt ? t.range+4 : std::max(1,t.range*2/3);
        const Entity* aim = nullptr;
        std::pair<int,int> best{};
        for (const auto& foe : f.entities) {
            if (foe.side == e.side || !seen(e.side,foe)) continue;
            const int d = distance2(e.cell,foe.cell);
            if (d > reach*reach) continue;
            const std::pair score{hunt ? target_score(spec.priority,foe) : 0,d};
            if (!aim || score < best) { best = score; aim = &foe; }
        }
        if (!aim) return;
        if (hunt) {
            command(e,{Command::attack,e.id,{},aim->id});
            return;
        }
        int farthest = distance2(e.cell,aim->cell);
        for (auto d : directions) {
            const Cell next{e.cell.x+d.x,e.cell.y+d.y};
            const int gap = distance2(next,aim->cell);
            if (gap > farthest && legal_step(e.cell,next,spec.travel)) {
                farthest = gap;
                m.transit = next;
            }
        }
        if (m.transit) occupancy(*m.transit,spec.travel) = e.id;
    }

    void move(std::size_t i) {
        auto& e = f.entities[i];
        auto& brain = motion[i];
        const auto& t = type(e.type);
        if (!t.speed || e.disabled) return;
        const auto spec = behavior(t.behavior);
        if (spec.stance != Stance::standard) react(e,brain,t,spec);
        if (!brain.transit) {
            if (e.action == Command::stop) return;
            if (brain.retry) { --brain.retry; return; }
            Cell goal = e.destination;
            int range = 0;
            if (e.action == Command::harvest) {
                if (!harvest(e, brain, goal)) return;
                range = 1;
            } else if (e.action == Command::attack) {
                const auto* target = entity(e.target);
                if (target && seen(e.side,*target)) {
                    e.destination = goal = target->cell;
                    range = t.range;
                } else {
                    // Don't track a unit that left sight. Advance only to the
                    // last position the issuing side actually saw.
                    e.target = 0;
                    e.action = Command::move;
                }
            }
            if (e.action == Command::move && !clear(goal,spec.travel)) range = 1;
            if (arrived(e.cell, goal, range, e.action,spec)) {
                if (e.action == Command::move) e.action = Command::stop;
                return;
            }
            brain.transit = route(e, goal, range);
            if (!brain.transit) {
                brain.retry = 6 + int(e.id % 5);
                if (e.action == Command::harvest) redirect_worker(e, brain);
                return;
            }
            occupancy(*brain.transit,spec.travel) = e.id;
        }
        const auto to = *brain.transit;
        e.facing = facing(e.cell, to);
        int speed = e.cell.x == to.x || e.cell.y == to.y ? t.speed : (181 * t.speed + 128) / 256;
        if (brain.haste) speed += (speed+1)/2;
        if (e.slowed) speed = std::max(1,speed/2);
        e.x256 += std::clamp(to.x * 256 - e.x256, -speed, speed);
        e.y256 += std::clamp(to.y * 256 - e.y256, -speed, speed);
        if (e.x256 == to.x * 256 && e.y256 == to.y * 256) {
            occupancy(e.cell,spec.travel) = 0;
            e.cell = to;
            brain.transit.reset();
            dirty[e.side] = true;
        }
    }

    void combat() {
        // Commit a whole volley together, so two headquarters can fall on
        // the same tick. New effects never change another unit's current shot.
        struct Hit {
            int damage{}, piercing{}, heal{}, burn{}, frost{}, emp{};
            Id attacker{};
        };
        const std::size_t end = f.entities.size();
        std::vector<Hit> hits(end);
        for (std::size_t i = 0; i < end; ++i) {
            auto& e = f.entities[i];
            auto& m = motion[i];
            const auto& t = type(e.type);
            if (!t.damage || (m.cooldown && --m.cooldown) || !active(e)) continue;
            const auto spec = behavior(t.behavior);
            const int reach = spec.stance == Stance::ambush ? std::max(1,t.range/2) : t.range;
            std::size_t aim = end;
            std::pair<int,int> best{};
            for (std::size_t j = 0; j < end; ++j) {
                const auto& other = f.entities[j];
                if (other.side == e.side || !seen(e.side,other)) continue;
                const int d = distance2(e.cell,other.cell);
                const bool focus = e.action == Command::attack && e.target == other.id;
                if (d > t.range*t.range || (!focus && d > reach*reach)) continue;
                const std::pair score{target_score(spec.priority,other),d};
                if (!focus && aim != end && score >= best) continue;
                if (!arrived(e.cell,other.cell,t.range,Command::attack,spec)) continue;
                aim = j;
                best = score;
                if (focus) break;
            }
            if (aim == end) continue;
            const auto& target = f.entities[aim];
            e.facing = facing(e.cell,target.cell);
            m.cooldown = m.haste ? (2*t.cooldown + 2)/3 : t.cooldown;
            m.revealed = 60;
            f.shots.push_back({e.id,target.id,e.cell,target.cell,e.side});
            const auto hit = [&](std::size_t victim, int points) {
                auto& h = hits[victim];
                h.attacker = e.id;
                if (spec.weapon == Weapon::pierce) h.piercing += points;
                else {
                    if (enhanced && kit(f.entities[victim]).support == Support::armor) points -= points/4;
                    h.damage += std::max(1,points);
                }
            };
            int points = t.damage;
            const auto& victim = type(target.type);
            switch (spec.weapon) {
            case Weapon::mortar:
                if (spec.travel==Travel::air && !mobile(victim.role)) points += std::max(1,points/2);
                break;
            case Weapon::siege: if (!mobile(victim.role)) points *= 2; break;
            case Weapon::execute: if (target.hp * 3 < victim.hp) points *= 2; break;
            case Weapon::leech: hits[i].heal += std::max(1,points/2); break;
            case Weapon::fire: hits[aim].burn = std::max({1,hits[aim].burn,points/4}); break;
            case Weapon::frost: hits[aim].frost = 40; break;
            case Weapon::emp: hits[aim].emp = 20; break;
            case Weapon::flak:
            case Weapon::blast:
                for (std::size_t j = 0; j < end; ++j) {
                    const auto& other = f.entities[j];
                    if (j == aim || other.side == e.side || distance2(other.cell,target.cell) > 4) continue;
                    if (spec.weapon == Weapon::blast || kit(other).travel == Travel::air) hit(j,points/2);
                }
                if (spec.weapon == Weapon::flak && is_air(victim.behavior)) points *= 2;
                break;
            case Weapon::chain: {
                std::size_t last = aim;
                for (int split : {2,4}) {
                    std::size_t next = end;
                    int distance = 10;
                    const auto& from = f.entities[last];
                    for (std::size_t j = 0; j < end; ++j) {
                        const auto& other = f.entities[j];
                        if (j == aim || j == last || other.side == e.side || !seen(e.side,other)) continue;
                        const int d = distance2(from.cell,other.cell);
                        if (d < distance) { next = j; distance = d; }
                    }
                    if (next == end) break;
                    f.shots.push_back({e.id,f.entities[next].id,from.cell,f.entities[next].cell,e.side});
                    hit(next,points/split);
                    last = next;
                }
                break;
            }
            default: break;
            }
            hit(aim,points);
        }
        bool dead = false;
        bool base[2]{};
        for (std::size_t i = 0; i < end; ++i) {
            auto& e = f.entities[i];
            auto& h = hits[i];
            if (enhanced) {
                auto& m = motion[i];
                if (e.burn) {
                    if (--e.burn % ticks_per_second == 0) h.damage += m.burn_damage;
                    if (!e.burn) m.burn_damage = 0;
                }
                // Repeated incendiary hits strengthen an existing burn without
                // resetting its pulse timer. They can reignite an expired one.
                if (h.burn) {
                    if (!e.burn) e.burn = 60;
                    m.burn_damage = std::max(m.burn_damage,h.burn);
                }
                e.slowed = std::max({0,e.slowed-1,h.frost});
                const int disable = std::max({0,e.disabled-1,h.emp});
                if ((!disable) != (!e.disabled)) dirty[e.side] = true;
                e.disabled = disable;
                if (h.attacker) { m.attacker = h.attacker; m.vengeance = 80; }
                if (h.damage || h.piercing) {
                    m.revealed = 60;
                    m.quiet = 0;
                    const int absorbed = std::min(e.shield,h.damage);
                    e.shield -= absorbed;
                    h.damage -= absorbed;
                }
                e.hp = std::clamp(e.hp+h.heal-h.damage-h.piercing,0,type(e.type).hp);
            } else e.hp = std::max(0,e.hp-h.damage);
            if (!e.hp) dead = true;
            else if (type(e.type).role == Role::headquarters) base[e.side] = true;
        }
        if (dead && enhanced) {
            for (const auto& wreck : f.entities) {
                if (wreck.hp) continue;
                for (const auto& collector : f.entities) {
                    if (!collector.hp || collector.side == wreck.side || distance2(wreck.cell,collector.cell) > 25 ||
                        kit(collector).support != Support::salvage || !active(collector)) continue;
                    auto& money = f.sides[collector.side].credits;
                    if (money < 1'000'000'000) money = std::min(1'000'000'000,money + type(wreck.type).cost/5);
                    break;
                }
            }
        }
        if (dead) remove_dead();
        if (!base[human] && !base[computer]) f.result = Result::draw;
        else if (!base[human]) f.result = Result::defeat;
        else if (!base[computer]) f.result = Result::victory;
    }

    // All construction and production uses the same commands and prices as
    // the player. Prioritize restoring power, factories and lost workers.
    const Type* cheapest(Role role) const {
        const Type* result = nullptr;
        for (const auto& t : def.types)
            if (t.role == role && permitted(t, computer) && (!result || t.cost < result->cost)) result = &t;
        return result;
    }
    int planned(Role role) const {
        int total = 0;
        for (const auto& e : f.entities) {
            if (e.side != computer) continue;
            if (type(e.type).role == role) ++total;
            for (auto id : e.queue) if (type(id).role == role) ++total;
        }
        return total;
    }
    bool construct(const Type& wanted, Cell anchor) {
        const Type* t = &wanted;
        while (!has(computer, t->prerequisite)) t = &type(t->prerequisite);
        if (t->role == Role::headquarters || f.sides[computer].credits < t->cost ||
            std::ranges::any_of(f.entities, [=](const Entity& e) {
                return e.side == computer && e.type == t->id && e.construction;
            })) return false;
        int best = std::numeric_limits<int>::max();
        Cell site{};
        const int reach = def.build_radius;
        for (const auto& base : f.entities) {
            if (base.side != computer || base.construction || mobile(type(base.type).role)) continue;
            for (int y = std::max(0,base.cell.y-reach); y <= std::min(map.height-1,base.cell.y+reach); ++y) {
                for (int x = std::max(0,base.cell.x-reach); x <= std::min(map.width-1,base.cell.x+reach); ++x) {
                    const Cell c{x,y};
                    int score = distance2(c,anchor);
                    if (score >= best || distance2(base.cell,c) > reach*reach ||
                        !clear(c) || !visible(computer,c)) continue;
                    int exits = 0;
                    for (auto d : directions) {
                        const Cell next{x+d.x,y+d.y};
                        if (legal_step(c,next)) ++exits;
                        if (map.contains(next) && node(next) >= 0) score += 100;
                    }
                    if (!exits) continue;
                    score += 6 * (8-exits);
                    if (score < best) { site = c; best = score; }
                }
            }
        }
        std::string why;
        return best != std::numeric_limits<int>::max() &&
               issue(computer, {Command::build,0,site,t->id}, why);
    }
    bool produce(const Type& t, Cell home) {
        if (!has(computer, t.producer)) return construct(type(t.producer), home);
        if (!has(computer, t.prerequisite)) return construct(type(t.prerequisite), home);
        for (const auto& e : f.entities) {
            if (e.side != computer || e.type != t.producer || !active(e) || !e.queue.empty()) continue;
            std::string why;
            if (issue(computer, {Command::train,e.id,{},t.id}, why)) return true;
        }
        return false;
    }
    void computer_turn() {
        Cell home{}, goal{};
        int troops = 0, attackers = 0;
        bool armor = false;
        for (const auto& e : f.entities) {
            if (e.side != computer) continue;
            const auto role = type(e.type).role;
            if (role == Role::headquarters) home = e.cell;
            if (role == Role::fighter) ++troops;
        }
        // Starting headquarters coordinates are public assault objectives.
        // Other targets must actually be in sight.
        for (const auto& start : def.starts) {
            if (start.side != human || type(start.type).role != Role::headquarters) continue;
            goal = start.cell;
            if (!visible(computer, goal)) break;
            const auto* enemy = entity(occupied[map.index(goal)]);
            if (enemy && enemy->side == human && type(enemy->type).role == Role::headquarters) break;
        }
        const Entity* danger = nullptr;
        for (const auto& e : f.entities) {
            if (e.side == computer || !seen(computer,e)) continue;
            const auto& t = type(e.type);
            if (t.role == Role::headquarters) goal = e.cell;
            if (t.damage && (t.hp >= 240 || t.role == Role::turret)) armor = true;
            if (t.damage && distance2(home,e.cell) <= 144) {
                ++attackers;
                if (!danger || distance2(home,e.cell) < distance2(home,danger->cell)) danger = &e;
            }
        }
        if (!troops) attacking = false;
        if (troops >= def.attack_group || (troops && !planned(Role::factory))) attacking = true;
        const Deposit* field = nullptr;
        for (const auto& ore : f.deposits) {
            if (!ore.amount || !f.visibility[computer][map.index(ore.cell)]) continue;
            if (!field || distance2(ore.cell,home) < distance2(field->cell,home)) field = &ore;
        }
        for (auto& e : f.entities) {
            if (e.side != computer || e.construction) continue;
            const auto& t = type(e.type);
            if (t.role == Role::harvester && e.action != Command::harvest) {
                if (const auto* ore = nearest_ore(e)) command(e, {Command::harvest,e.id,ore->cell});
                continue;
            }
            if (t.role != Role::fighter) continue;
            const Entity* aim = danger;
            if (!aim) {
                int best = std::numeric_limits<int>::max();
                for (const auto& foe : f.entities) {
                    if (foe.side == computer || !seen(computer,foe)) continue;
                    const auto& other = type(foe.type);
                    const int d = distance2(e.cell,foe.cell);
                    if (!attacking && d > 64) continue;
                    const int score = d + (other.damage ? 0 : other.role == Role::headquarters ? 12 : 24);
                    if (score < best) { aim = &foe; best = score; }
                }
            }
            if (aim) {
                if (e.action != Command::attack || e.target != aim->id)
                    command(e, {Command::attack,e.id,{},aim->id});
            } else if (attacking || (!field && e.action == Command::stop)) {
                if (e.action != Command::move || e.destination != goal) command(e, {Command::move,e.id,goal});
            }
        }

        const auto& team = f.sides[computer];
        const auto* worker = cheapest(Role::harvester);
        const auto* light = cheapest(Role::fighter);
        const auto* generator = cheapest(Role::generator);
        const auto* mill = cheapest(Role::refinery);
        const auto* turret = cheapest(Role::turret);
        const int workers = planned(Role::harvester);
        int projected = team.supply - team.demand;
        for (const auto& e : f.entities)
            if (e.side == computer && e.construction) projected += type(e.type).power;
        if (projected < 0 && generator && construct(*generator,home)) return;
        if (!workers && field && worker) {
            if (produce(*worker,home)) return;
            if (team.credits < worker->cost && light && team.credits >= light->cost) produce(*light,home);
            return;
        }
        if (attackers && !planned(Role::turret) && turret && construct(*turret,home)) return;
        if (field && mill && !planned(Role::refinery) && construct(*mill,field->cell)) return;
        if (field && worker && workers == 1 && !attackers && produce(*worker,home)) return;
        if (!light) return;
        if (!attackers && troops >= 2 && planned(Role::factory) < 2 &&
            team.credits >= type(light->producer).cost + 2*light->cost &&
            construct(type(light->producer),home)) return;

        // Favor durable long-range units against armor or static defenses.
        // Otherwise alternate cheap patrols with occasional heavier support.
        const Type* choice = light;
        if (armor || (attackers <= 1 && troops % 3 == 1)) {
            const auto strength = [](const Type& t) {
                return t.hp + 12*t.range + (100*t.damage)/t.cooldown;
            };
            for (const auto& t : def.types)
                if (t.role == Role::fighter && permitted(t,computer) && t.cost <= team.credits &&
                    strength(t) > strength(*choice)) choice = &t;
        }
        if (troops < std::max(16, 2 * def.attack_group))
            if (!produce(*choice,home) && choice != light) produce(*light,home);
    }

    void step() {
        if (f.result != Result::playing) return;
        f.shots.clear();
        if (f.tick == std::numeric_limits<int>::max()) { f.result = Result::draw; return; }
        ++f.tick;
        if (!def.duel && (f.tick - 1) % ticks_per_second == 0) computer_turn();
        if (enhanced) support();
        production();
        for (std::size_t i = 0; i < f.entities.size(); ++i) move(i);
        sight();
        if (enhanced) concealment();
        combat();
        sight();
        if (enhanced) concealment();
        if (f.result == Result::playing && def.goal.kind) update_goal(map,def,f);
    }

    std::uint32_t checksum() const {
        Digest hash{project_hash};
        hash.put(f.tick); hash.put(static_cast<unsigned>(f.result));
        hash.put(next_id); hash.put(attacking);
        if (def.goal.kind) hash.put(f.progress);
        for (const auto& team : f.sides) {
            hash.put(team.credits); hash.put(team.supply); hash.put(team.demand);
            hash.put(team.harvested); hash.put(team.produced); hash.put(team.built);
        }
        hash.put(static_cast<unsigned>(f.entities.size()));
        for (std::size_t i = 0; i < f.entities.size(); ++i) {
            const auto& e = f.entities[i];
            const auto& m = motion[i];
            hash.put(e.id); hash.put(e.type); hash.put(e.side); hash.put(e.cell);
            hash.put(e.hp); hash.put(e.facing); hash.put(e.x256); hash.put(e.y256);
            hash.put(e.cargo); hash.put(e.construction); hash.put(e.production);
            hash.put(static_cast<unsigned>(e.queue.size()));
            for (auto id : e.queue) hash.put(id);
            hash.put(static_cast<unsigned>(e.action)); hash.put(e.destination); hash.put(e.target);
            hash.put(m.transit.has_value());
            if (m.transit) hash.put(*m.transit);
            hash.put(m.retry); hash.put(m.cooldown); hash.put(m.loading); hash.put(m.unloading); hash.put(m.returning);
            if (enhanced) {
                hash.put(e.shield); hash.put(e.burn); hash.put(e.slowed); hash.put(e.disabled); hash.put(e.concealed);
                hash.put(m.revealed); hash.put(m.quiet); hash.put(m.burn_damage); hash.put(m.vengeance); hash.put(m.attacker);
                if (kit(e).stance == Stance::retaliate) hash.put(m.retaliating);
            }
        }
        for (const auto& ore : f.deposits) { hash.put(ore.cell); hash.put(ore.amount); }
        for (const auto& field : f.visibility)
            for (auto cell : field) hash.value = (hash.value ^ cell) * 16777619u;
        return hash.value;
    }
};

World::World(const Project& map, const Definition& definition)
    : impl_(std::make_unique<Impl>(map, definition)) {}
World::~World() = default;
const State& World::state() const { return impl_->f; }
bool World::can_issue(int side, const Order& order, std::string& reason) const {
    return impl_->can_issue(side, order, reason);
}
bool World::issue(int side, const Order& order, std::string& reason) {
    return impl_->issue(side, order, reason);
}
void World::step() { impl_->step(); }
std::uint32_t World::checksum() const { return impl_->checksum(); }

} // namespace sy::rts
