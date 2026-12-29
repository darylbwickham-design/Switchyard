#include "group_orders.hpp"
#include "sim.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <stdexcept>

namespace {
using namespace sy;

void require(bool expected, const char* failure) {
    if (!expected) throw std::runtime_error(failure);
}

Project formation_project() {
    Project project;
    project.title = "Squad formation test";
    project.width = 24;
    project.height = 12;
    project.objective = ObjectiveMode::survival;
    project.deadline_ticks = 3000;
    project.terrain.assign(static_cast<std::size_t>(project.width * project.height), Terrain{Tile::dirt});
    project.placements = {{1, Actor::walker, {2, 4}}, {2, Actor::crawler, {2, 8}}, {3, Actor::scout, {3, 6}},
                          {4, Actor::shed, {16, 6}}};
    return project;
}

void test_formations() {
    const auto project = formation_project();
    Session game(project);
    const std::array ids{3u, 1u, 2u, 4u, 1u};
    const auto orders = plan_group_move(project, game.snapshot(), ids, {16, 6});
    require(orders.size() == 3, "Formation included a prop or lost a mobile unit.");
    require(orders[0].actor == 1 && orders[1].actor == 2 && orders[2].actor == 3, "Formation order was unstable.");
    for (const auto& order : orders) {
        require(order.destination != Cell{16, 6}, "Formation used a prop's cell.");
        require(std::ranges::count(orders, order.destination, &FormationOrder::destination) == 1,
                "Two units were assigned the same destination.");
        require(game.move(order.actor, order.destination), "A formation move was rejected.");
    }
    for (int tick = 0; tick < 700; ++tick) game.step();
    for (const auto& order : orders) {
        const auto member = std::ranges::find(game.snapshot().units, order.actor, &Unit::id);
        require(member != game.snapshot().units.end() && member->cell == order.destination,
                "The group did not reach its distinct destination cells.");
    }
}

void test_obstacles() {
    auto project = formation_project();
    for (int y = 0; y < project.height; ++y) project.terrain[project.index({15, y})].elevation = 3;
    project.terrain[project.index({16, 2})].low_road = true;
    Session game(project);
    auto frame = game.snapshot();
    frame.flooded = true;
    const std::array ids{1u, 2u, 3u};
    const std::array closed{Cell{17, 3}, Cell{17, 4}};
    const auto orders = plan_group_move(project, frame, ids, {16, 3}, closed);
    require(orders.size() == 3, "Expected to find space on the right bank.");
    for (const auto& order : orders) {
        require(order.destination.x > 15 && order.destination != Cell{16, 2} &&
                    std::ranges::find(closed, order.destination) == closed.end(),
                "Formation crossed a cliff, flooded road or closed region.");
    }
    require(plan_group_move(project, frame, ids, {17, 3}, closed).empty(), "The clicked gate is closed.");
    require(plan_group_move(project, frame, ids, {-1, -1}).empty(), "An off-map click issued formation orders.");
    const std::array boxed_in{Cell{17, 3}, Cell{16, 4}};
    const auto one_cell = plan_group_move(project, frame, ids, {16, 3}, boxed_in);
    require(one_cell.size() == 1 && one_cell.front().destination == Cell{16, 3},
            "The formation planner crossed a sealed barrier to find extra slots.");
}
} // namespace

int main() try {
    test_formations();
    test_obstacles();
    std::cout << "Formation slots are deterministic, legal and reachable in the open test map.\n";
    return 0;
} catch (const std::exception& trouble) {
    std::cerr << trouble.what() << '\n';
    return 1;
}
