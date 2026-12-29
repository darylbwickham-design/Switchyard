#include "group_orders.hpp"
#include "rts_behaviors.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>

namespace sy {
namespace {

bool mobile_friend(const Unit& unit) {
    return unit.hp > 0 && (unit.kind == Actor::walker || unit.kind == Actor::scout || unit.kind == Actor::crawler);
}

int distance_squared(Cell from, Cell to) {
    const int x = from.x - to.x, y = from.y - to.y;
    return x * x + y * y;
}

} // namespace

std::vector<FormationOrder> plan_group_move(const Project& project, const Snapshot& frame,
                                            std::span<const std::uint32_t> ids, Cell destination,
                                            std::span<const Cell> closed) {
    if (!project.contains(destination) || ids.empty()) return {};
    std::vector<const Unit*> members;
    for (const auto& unit : frame.units) {
        if (!mobile_friend(unit) || std::ranges::find(ids, unit.id) == ids.end()) continue;
        members.push_back(&unit);
        if (members.size() == max_control_group) break;
    }
    if (members.empty()) return {};
    std::ranges::sort(members, {}, &Unit::id);

    std::vector<bool> visited(project.terrain.size()), occupied(project.terrain.size()), blocked(project.terrain.size());
    for (const auto cell : closed)
        if (project.contains(cell)) blocked[project.index(cell)] = true;
    for (const auto& unit : frame.units) {
        if (!unit.hp || !project.contains(unit.cell)) continue;
        if (std::ranges::find(members, unit.id, &Unit::id) == members.end()) occupied[project.index(unit.cell)] = true;
    }
    const bool wheels = std::ranges::any_of(members, [](const Unit* unit) { return unit->kind != Actor::walker; });
    const auto passable = [&](Cell cell) {
        const auto slot = project.index(cell);
        const auto& terrain = project.terrain[slot];
        return !blocked[slot] && terrain.tile != Tile::water && !(wheels && frame.flooded && terrain.low_road);
    };
    if (!passable(destination)) return {};

    std::vector<Cell> queue{destination};
    std::vector<Cell> positions;
    visited[project.index(destination)] = true;
    positions.reserve(members.size());
    constexpr std::array neighbors{Cell{0, -1}, Cell{1, 0}, Cell{0, 1}, Cell{-1, 0}};
    for (std::size_t i = 0; i < queue.size() && positions.size() < members.size(); ++i) {
        const Cell cell = queue[i];
        const auto slot = project.index(cell);
        if (!occupied[slot]) positions.push_back(cell);
        const int height = project.terrain[slot].elevation;
        for (const auto delta : neighbors) {
            const Cell next{cell.x + delta.x, cell.y + delta.y};
            if (!project.contains(next)) continue;
            const auto index = project.index(next);
            if (visited[index] || !passable(next) || std::abs(project.terrain[index].elevation - height) > 1) continue;
            visited[index] = true;
            queue.push_back(next);
        }
    }

    std::vector<FormationOrder> orders;
    orders.reserve(positions.size());
    for (const auto position : positions) {
        const auto closest = std::ranges::min_element(members, {}, [&](const Unit* unit) {
            return distance_squared(unit->cell, position);
        });
        orders.push_back({(*closest)->id, position});
        members.erase(closest);
    }
    std::ranges::sort(orders, {}, &FormationOrder::actor);
    return orders;
}

std::vector<FormationOrder> plan_skirmish_move(const Project& map, const rts::Definition& def,
                                               const rts::State& state, std::span<const rts::Id> ids,
                                               Cell destination, int side) {
    using rts::Travel;
    if (ids.empty() || !map.contains(destination) || (side != rts::human && side != rts::computer)) return {};
    const auto& sight = state.visibility[side];
    const auto size = map.terrain.size();
    if (sight.size()!=size || size != std::size_t(map.width*map.height)) return {};

    // Preserve the exact slot ordering and paths of pre-profile order files.
    if (std::ranges::none_of(def.types, [](const auto& kind){return kind.behavior!=0;})) {
        if (ids.size()==1) return {{ids.front(),destination}};
        Snapshot frame;
        for (const auto& e:state.entities) {
            if (!map.contains(e.cell)) continue;
            const bool owned=e.side==side;
            if (!owned && sight[map.index(e.cell)]!=2)continue;
            const auto* t=rts::find_type(def,e.type);
            frame.units.push_back({e.id,owned&&t&&rts::mobile(t->role)?Actor::walker:Actor::shed,e.cell});
        }
        std::vector<Cell> blocked;
        for(const auto& ore:state.deposits)
            if(ore.amount&&map.contains(ore.cell)&&sight[map.index(ore.cell)])blocked.push_back(ore.cell);
        return plan_group_move(map,frame,ids,destination,blocked);
    }

    std::array<std::vector<const rts::Entity*>,4> groups;
    std::vector<rts::Id> ground(size), sky(size);
    std::vector<bool> deposit(size), reserved(size);
    std::size_t selected = 0;
    for (const auto& e : state.entities) {
        if (!e.hp || !map.contains(e.cell)) continue;
        const auto index = map.index(e.cell);
        if (e.side != side && (sight[index] != 2 || e.concealed)) continue;
        const auto* t = rts::find_type(def,e.type);
        if (!t) continue;
        const auto mode = rts::behavior(t->behavior).travel;
        (mode == Travel::air ? sky : ground)[index] = e.id;
        if (e.side != side || e.construction || !rts::mobile(t->role) || selected == max_control_group ||
            std::ranges::find(ids,e.id) == ids.end()) continue;
        groups[unsigned(mode)].push_back(&e);
        ++selected;
    }
    if (!selected) return {};
    for (const auto& ore : state.deposits) {
        if (ore.amount && map.contains(ore.cell) && sight[map.index(ore.cell)]) deposit[map.index(ore.cell)] = true;
    }

    // Place the most terrain-constrained groups first. A mixed shoreline
    // click anchors vessels in nearby water and vehicles on the closest bank.
    // Air and surface actors have independent occupancy but a formation keeps
    // distinct destinations so both layers remain easy to select.
    std::vector<FormationOrder> orders;
    constexpr std::array neighbors{Cell{0,-1},Cell{1,0},Cell{0,1},Cell{-1,0}};
    for (auto mode : {Travel::naval,Travel::land,Travel::amphibious,Travel::air}) {
        auto& members = groups[unsigned(mode)];
        if (members.empty()) continue;
        const auto& layer = mode == Travel::air ? sky : ground;
        const auto water = [&](Cell c) { return map.terrain[map.index(c)].tile == Tile::water; };
        const auto legal = [&](Cell cell) {
            if (mode == Travel::air) return true;
            return !deposit[map.index(cell)] && (mode == Travel::amphibious || water(cell) == (mode == Travel::naval));
        };
        Cell start = destination;
        if (!legal(start)) {
            if (members.size()==selected) continue;
            int best = 37;
            for (int y=std::max(0,destination.y-6); y<=std::min(map.height-1,destination.y+6); ++y) {
                for (int x=std::max(0,destination.x-6); x<=std::min(map.width-1,destination.x+6); ++x) {
                    const Cell c{x,y};
                    const int dist = distance_squared(c,destination);
                    if (dist < best && legal(c)) { best=dist; start=c; }
                }
            }
            if (best==37) continue;
        }
        std::vector<bool> visited(size);
        std::vector<Cell> queue{start};
        visited[map.index(start)] = true;
        for (std::size_t i=0; i<queue.size() && !members.empty(); ++i) {
            const auto cell = queue[i];
            const auto index = map.index(cell);
            if (!reserved[index]) {
                const auto closest = layer[index]
                    ? std::ranges::find(members,layer[index],&rts::Entity::id)
                    : std::ranges::min_element(members,{},[&](const auto* e) { return distance_squared(cell,e->cell); });
                if (closest != members.end()) {
                    orders.push_back({(*closest)->id,cell});
                    reserved[index] = true;
                    members.erase(closest);
                }
            }
            for (auto dir : neighbors) {
                const Cell next{cell.x+dir.x,cell.y+dir.y};
                if (!map.contains(next) || visited[map.index(next)] || !legal(next)) continue;
                if (mode != Travel::air && !water(cell) && !water(next) &&
                    std::abs(map.terrain[index].elevation-map.terrain[map.index(next)].elevation)>1) continue;
                visited[map.index(next)] = true;
                queue.push_back(next);
            }
        }
    }
    std::ranges::sort(orders,{},&FormationOrder::actor);
    return orders;
}

} // namespace sy
