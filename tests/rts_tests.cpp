#include "rts.hpp"
#include "model.hpp"

#include <algorithm>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
using namespace sy::rts;
using sy::Project;
using sy::Cell;
using sy::Tile;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

Project arena() {
    Project p;
    p.width = 64;
    p.height = 48;
    p.terrain.resize(p.width*p.height);
    return p;
}

Definition quiet(const Project& p) {
    auto d = defaults(p);
    d.starts = {{human,1,{4,4}}, {computer,1,{59,43}}};
    d.deposits.clear();
    d.factions[computer].credits = 0;
    return d;
}
void advance(World& world, int n) {
    while (n-- && world.state().result == Result::playing) world.step();
}
const Entity& get(const State& f, Id id) {
    const auto it = std::ranges::find(f.entities, id, &Entity::id);
    if (it == f.entities.end()) throw std::runtime_error("Expected a live actor");
    return *it;
}
void direct(World& world, Order order) {
    const auto before = world.checksum();
    std::string error;
    if (!world.can_issue(human, order, error)) throw std::runtime_error(error);
    check(world.checksum() == before, "Previewing an order changed the match");
    if (!world.issue(human, order, error)) throw std::runtime_error(error);
}
void deny(World& world, Order order) {
    const auto before = world.checksum();
    std::string error;
    check(!world.issue(human, order, error) && !error.empty() && before == world.checksum(),
          "Illegal order accepted or modified state");
}

void economy() {
    const auto p = arena();
    auto d = quiet(p);
    d.starts.push_back({human,5,{5,4}});
    d.deposits = {{{9,4},130}};
    World w(p,d);
    const auto& f = w.state();
    const auto& team = f.sides[human];
    deny(w,{Command::move,2,{10,10}});
    deny(w,{Command::harvest,1,{9,4}});
    deny(w,{Command::build,0,{9,4},2});
    deny(w,{Command::build,0,{5,4},2});
    deny(w,{Command::build,0,{60,41},2});
    deny(w,{Command::build,0,{12,4},2});
    direct(w,{Command::harvest,3,{9,4}});
    bool loaded = false;
    for (int i = 0; i < 300; ++i) {
        w.step();
        const auto& worker = get(f,3);
        if (worker.cargo == 100 && team.harvested == 0) loaded = true;
        check(worker.cargo + team.harvested + f.deposits.front().amount == 130,
              "Harvest generated or lost ore");
    }
    check(loaded && team.harvested == 130 && team.credits == 1030 && !f.deposits.front().amount &&
          get(f,3).action == Command::stop, "Ore did not make a full and a partial delivery");
    direct(w,{Command::build,0,{9,4},4});
    const auto factory = f.entities.back().id;
    check(get(f,factory).construction == 150 && team.credits == 690, "No construction site or wrong price");
    advance(w,40);
    deny(w,{Command::train,factory,{},6});
    direct(w,{Command::cancel,factory});
    check(team.credits == 1030 && f.entities.size() == 3, "Construction refund failed");
    direct(w,{Command::build,0,{9,4},4});
    const auto bay = f.entities.back().id;
    check(bay > factory, "Reused a cancelled actor ID");
    advance(w,150);
    check(!get(f,bay).construction && get(f,bay).hp == 620 && team.built == 1 &&
          team.supply == 10 && team.demand == 20, "Construction did not complete");
    deny(w,{Command::train,bay,{},8});
    direct(w,{Command::train,bay,{},6});
    direct(w,{Command::train,bay,{},5});
    direct(w,{Command::cancel,bay});
    advance(w,80);
    check(get(f,bay).queue.size() == 1 && get(f,bay).production == 70 && team.credits == 570,
          "Underpowered factory ran or cancelled the wrong job");
    direct(w,{Command::build,0,{12,4},2});
    advance(w,70);
    check(get(f,bay).production == 69 && team.supply == 55, "Powered factory did not resume");
    advance(w,69);
    check(team.produced == 1 && f.entities.back().type == 6 && get(f,bay).queue.empty(),
          "Completed fighter did not spawn");
}

void queue_and_technology() {
    auto p = arena();
    auto d = quiet(p);
    d.starts.push_back({human,2,{2,3}});
    d.starts.push_back({human,4,{8,4}});
    d.starts.push_back({human,5,{9,4}});
    d.factions[human].credits = 10000;
    // All four cardinal factory exits are sealed. Diagonal clipping through
    // either corner is forbidden. Moving the hauler releases the east exit.
    for (const auto c : {Cell{7,4},Cell{8,3},Cell{8,5}}) p.terrain[p.index(c)].tile = Tile::water;
    auto custom = *find_type(d,6);
    custom.id = 501; custom.name = "Needle"; custom.ticks = 3;
    custom.prerequisite = 3; custom.faction = human;
    d.types.push_back(custom);
    custom.id = 502; custom.name = "Enemy interceptor"; custom.faction = computer;
    d.types.push_back(custom);
    std::stringstream encoded;
    write(encoded,d);
    std::string header, error;
    Definition parsed;
    check((encoded >> header) && header == "skirmish" && read(encoded,parsed,error) && d == parsed,
          "RTS catalogue round trip failed");
    World w(p,parsed);
    const auto& f = w.state();
    deny(w,{Command::train,4,{},501});
    direct(w,{Command::build,0,{3,6},3});
    advance(w,110);
    deny(w,{Command::train,4,{},502});
    for (int i=0; i<8; ++i) direct(w,{Command::train,4,{},501});
    deny(w,{Command::train,4,{},501});
    advance(w,10);
    check(!f.sides[human].produced && get(f,4).production == 1 && get(f,4).queue.size() == 8,
          "Blocked exit lost a unit or clipped through a corner");
    direct(w,{Command::move,5,{13,4}});
    advance(w,15);
    check(f.sides[human].produced == 1 && f.entities.back().type == 501 &&
          get(f,4).queue.size() == 7, "Factory did not recover after clearing the exit");
}

void scouting() {
    auto p = arena();
    auto d = quiet(p);
    d.starts[1].cell = {32,4};
    d.starts.push_back({human,6,{5,4}});
    for (int y=0; y<p.height; ++y)
        if (y != 12) p.terrain[p.index({14,y})].tile = Tile::water;
    p.terrain[p.index({9,5})].elevation = 5;
    World w(p,d);
    const auto& f = w.state();
    check(f.visibility[human][p.index({32,4})] == 0, "Enemy base visible before scouting");
    deny(w,{Command::attack,3,{},2});
    deny(w,{Command::move,3,{14,4}});
    direct(w,{Command::move,3,{27,4}});
    bool crossed = false;
    for (int i=0; i<500 && get(f,3).cell != Cell{27,4}; ++i) {
        w.step();
        const auto c = get(f,3).cell;
        check(p.terrain[p.index(c)].tile != Tile::water && c != Cell{9,5}, "Unit crossed invalid terrain");
        if (c == Cell{14,12}) crossed = true;
    }
    check(crossed && f.visibility[human][p.index({32,4})] == 2 &&
          f.visibility[human][p.index({14,12})] == 1, "Scouting failed to preserve explored terrain");
    direct(w,{Command::attack,3,{},2});
    advance(w,1800);
    check(f.result == Result::victory && !f.shots.empty(), "Player failed to destroy a visible headquarters");
    const auto terminal = w.checksum();
    w.step();
    check(w.checksum() == terminal, "Finished game changed");
}

void artillery() {
    auto p = arena();
    auto d = quiet(p);
    d.starts[1].cell = {8,4};
    auto& hq = d.types.front();
    hq.range = 5; hq.damage = hq.hp = 100; hq.cooldown = 3;
    p.terrain[p.index({6,4})].elevation = 3;
    World blocked(p,d);
    advance(blocked,10);
    check(blocked.state().shots.empty() && blocked.state().entities.size() == 2,
          "High ridge did not stop direct fire");
    p.terrain[p.index({6,4})].elevation = 0;
    World duel(p,d);
    duel.step();
    check(duel.state().result == Result::draw && duel.state().shots.size() == 2 &&
          duel.state().entities.empty(), "Simultaneous loss should be a draw");
}

void bootstrap() {
    const auto p = arena();
    auto d = quiet(p);
    d.factions[computer].credits = 900;
    d.deposits.push_back({{55,40},5000});
    World match(p,d);
    const auto& f = match.state();
    advance(match,3000);
    const auto& side = f.sides[computer];
    check(side.built >= 3 && side.harvested >= 500 && side.produced >= 4 && f.result == Result::defeat,
          "Opponent could not recover an economy from headquarters only");
}

void unreachable_resources() {
    auto p = arena();
    auto d = quiet(p);
    d.starts.push_back({human,5,{12,4}});
    d.starts.push_back({human,3,{15,4}});
    d.deposits = {{{15,5},100},{{12,5},90}};
    for (int y = 0; y < p.height; ++y) p.terrain[p.index({14,y})].tile = Tile::water;
    World w(p,d);
    direct(w,{Command::harvest,3,{15,5}});
    advance(w,200);
    check(w.state().sides[human].harvested == 90 && w.state().deposits[0].amount == 100,
          "Worker did not recover from an inaccessible deposit and refinery");
}

void recovery() {
    const auto p = arena();
    auto d = defaults(p);
    const auto worker = std::ranges::find_if(d.starts, [](const Start& s) {
        return s.side == computer && s.type == 5;
    });
    const auto id = static_cast<Id>(worker - d.starts.begin()) + 1;
    auto ambusher = *find_type(d,6);
    ambusher.id = 100; ambusher.faction = human;
    ambusher.damage = 500; ambusher.cooldown = 1200;
    d.types.push_back(ambusher);
    d.starts.push_back({human,100,{worker->cell.x,worker->cell.y+1}});
    World game(p,d);
    const auto& f = game.state();
    direct(game,{Command::attack,f.entities.back().id,{},id});
    game.step();
    check(!std::ranges::any_of(f.entities, [](const Entity& e) { return e.type == 5 && e.side == computer; }),
          "Ambush did not eliminate the enemy worker");
    advance(game,450);
    check(f.sides[computer].produced && f.sides[computer].harvested &&
          std::ranges::any_of(f.entities, [id](const Entity& e) {
              return e.side == computer && e.type == 5 && e.id > id;
          }), "Opponent did not train a replacement and resume harvesting");
}

void invasion() {
    const auto p = arena();
    const auto d = defaults(p);
    World battle(p,d), replay(p,d);
    const auto& f = battle.state();
    while (f.result == Result::playing && f.tick < 6000) {
        battle.step();
        replay.step();
        if (f.tick % 10 == 0) check(battle.checksum() == replay.checksum(), "AI simulation diverged");
    }
    const auto& enemy = f.sides[computer];
    std::cout << "AI invasion tick " << f.tick << ", ore " << enemy.harvested
              << ", units " << enemy.produced << ", buildings " << enemy.built << '\n';
    check(enemy.harvested && enemy.produced && enemy.built, "AI did not harvest, expand and train");
    check(f.result == Result::defeat, "AI could not finish an undefended player");
}
}

int main() {
    try {
        economy();
        queue_and_technology();
        scouting();
        artillery();
        unreachable_resources();
        recovery();
        bootstrap();
        invasion();
        std::cout << "RTS tests passed\n";
    } catch (const std::exception& e) {
        std::cerr << "RTS test failed: " << e.what() << '\n';
        return 1;
    }
}
