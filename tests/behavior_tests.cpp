#include "model.hpp"
#include "rts_behaviors.hpp"
#include "rts_checkpoint.hpp"

#include <algorithm>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>

namespace {
using namespace sy::rts;
using sy::Project;
using sy::Cell;
using sy::Tile;

void check(bool ok, const char* text) {
    if (!ok) throw std::runtime_error(text);
}
Project map() {
    Project p;
    p.width = 32;
    p.height = 20;
    p.terrain.resize(p.width*p.height);
    return p;
}
Type& type(Definition& d, Id id) { return *std::ranges::find(d.types,id,&Type::id); }
Definition arena(const Project& p, Behavior spec = {}, Support defense = Support::none) {
    auto d = defaults(p);
    d.duel = true;
    d.fog = false;
    d.starts = {{human,1,{1,1}}, {computer,1,{30,18}}, {human,6,{8,8}}, {computer,2,{11,8}}};
    d.deposits.clear();
    auto& gun = type(d,6);
    gun.damage = 40;
    gun.range = 6;
    gun.cooldown = 100;
    gun.speed = 128;
    gun.behavior = spec.id();
    type(d,2).behavior = Behavior{Weapon::direct,defense}.id();
    return d;
}
const Entity& get(const World& w, Id id) {
    const auto& units = w.state().entities;
    const auto pos = std::ranges::find(units,id,&Entity::id);
    if (pos == units.end()) throw std::runtime_error("Missing test actor");
    return *pos;
}
void step(World& w, int count) { while (count-->0) w.step(); }
void issue(World& w, int side, const Order& order) {
    std::string error;
    if (!w.issue(side,order,error)) throw std::runtime_error(error);
}
void catalog() {
    std::set<std::string> names;
    for (int id = 0; id <= behavior_count; ++id) {
        check(behavior(id).id() == id,"Behavior encoding mismatch");
        check(names.insert(behavior_name(id)).second,"Duplicate behavior name");
        check(!behavior_description(id).empty(),"Empty description");
        for (int axis = 0; axis < 5; ++axis) {
            const int choice = behavior_choice(id,axis);
            const int next = (choice + 1) % behavior_options(axis);
            const int changed = with_behavior_choice(id,axis,next);
            check(behavior_choice(changed,axis) == next && with_behavior_choice(changed,axis,choice) == id,
                  "Changing one behavior axis modified another");
        }
    }
    auto p = map();
    auto d = arena(p,behavior(behavior_count));
    d.duel = false; // A launch option, not an authored property.
    std::stringstream stream;
    write(stream,d);
    Definition loaded;
    std::string error, header;
    stream >> header;
    check(header=="skirmish" && read(stream,loaded,error) && loaded == d,"Behavior data lost on round trip");
    type(d,6).behavior = behavior_count+1;
    check(!validate(p,d,error),"Unknown preset accepted");
}
void weapons() {
    auto p = map();
    for (auto weapon : {Weapon::blast, Weapon::chain}) {
        auto d = arena(p,{weapon});
        d.starts.push_back({computer,2,{11,10}});
        d.starts.push_back({computer,2,{11,13}});
        d.starts.push_back({human,2,{11,9}});
        World w(p,d);
        w.step();
        check(get(w,4).hp==270 && get(w,5).hp==290 && get(w,7).hp==310,"Splash damage or friendly fire error");
        check(get(w,6).hp == (weapon==Weapon::chain ? 300 : 310),"Chained hit range error");
    }
    for (auto defense : {Support::armor,Support::shield}) {
        auto d = arena(p,{},defense);
        World w(p,d);
        w.step();
        check(get(w,4).hp == (defense==Support::armor ? 280 : 310),"Damage mitigation error");
        if (defense == Support::shield) {
            check(get(w,4).shield==115,"Shield not consumed");
            step(w,79);
            check(get(w,4).shield==146,"Shield failed to recharge");
        }
        World v(p,arena(p,{Weapon::pierce},defense));
        v.step();
        check(get(v,4).hp==270,"Piercing did not bypass mitigation");
    }
    World siege(p,arena(p,{Weapon::siege}));
    siege.step();
    check(get(siege,4).hp==230,"Demolition damage error");
    auto d = arena(p,{Weapon::execute});
    type(d,6).cooldown = 1;
    type(d,2).hp = 170;
    World execution(p,d);
    step(execution,4);
    check(execution.state().entities.size()==3,"Execution did not kill a critically damaged enemy");
    d = arena(p,{Weapon::leech});
    d.starts[3].type = 8;
    World drain(p,d);
    drain.step();
    check(get(drain,3).hp==128,"Leech did not recover half the hit");
    d = arena(p,{Weapon::flak});
    d.starts[3].type = 5;
    d.starts.push_back({computer,5,{12,8}});
    type(d,5).behavior = Behavior{.travel=Travel::air}.id();
    World flak(p,d);
    flak.step();
    check(get(flak,4).hp==130 && get(flak,5).hp==190,"Flak failed to hit aircraft");
    p.terrain[p.index({9,8})].elevation = 7;
    World direct(p,arena(p)), indirect(p,arena(p,{Weapon::mortar}));
    direct.step();
    indirect.step();
    check(get(direct,4).hp==310 && get(indirect,4).hp==270,"Mortar/direct cover mismatch");
    World airborne(p,arena(p,{.weapon=Weapon::mortar,.travel=Travel::air}));
    airborne.step();
    check(get(airborne,4).hp==250,"Aircraft mortar did not bombard structure");
}
void effects() {
    auto p = map();
    World fire(p,arena(p,{Weapon::fire}));
    step(fire,61);
    check(get(fire,4).hp==240 && !get(fire,4).burn,"Incorrect fire duration or damage");
    for (const auto status : {Weapon::frost,Weapon::emp}) {
        auto d = arena(p,{status});
        d.starts[3].type = 5;
        World w(p,d);
        w.step();
        issue(w,computer,{Command::move,4,{18,8}});
        w.step();
        check(get(w,4).x256==11*256+(status==Weapon::emp ? 0 : 14),"Disabled or slowed unit moved incorrectly");
        step(w,39);
        check(!get(w,4).disabled && !get(w,4).slowed,"Status effect did not expire");
    }
    for (const auto power : {Support::repair, Support::barrier, Support::cleanse}) {
        auto d = arena(p,{Weapon::fire});
        d.starts.push_back({computer,5,{12,9}});
        type(d,5).behavior = Behavior{.support=power}.id();
        World w(p,d);
        step(w,20);
        if (power==Support::cleanse) check(!get(w,4).burn,"Cleanse missed a burning ally");
        if (power==Support::repair) check(get(w,4).hp==285,"Automatic repair amount incorrect");
        if (power==Support::barrier) check(get(w,4).hp==310 && get(w,4).shield==37,"Barrier failed");
    }
    World regen(p,arena(p,{},Support::regenerate));
    step(regen,60);
    check(get(regen,4).hp==282,"Self repair failed");
    auto d = arena(p,{.support=Support::salvage});
    type(d,2).hp=25;
    d.starts.push_back({human,6,{8,9}});
    World salvage(p,d);
    salvage.step();
    check(salvage.state().sides[human].credits==928,"Duplicate or missing salvage");
    d = arena(p,{.support=Support::haste});
    type(d,6).cooldown=3;
    World fast(p,d);
    issue(fast,human,{Command::move,3,{10,8}});
    fast.step();
    check(get(fast,3).x256==8*256+192,"Haste failed to increase speed");
    step(fast,2);
    check(get(fast,4).hp==230,"Haste failed to improve reload");
}
void tactics() {
    auto p = map();
    auto d = arena(p,{},Support::cloak);
    World hidden(p,d);
    std::string reason;
    const Order focus{Command::attack,3,{},4};
    hidden.step();
    check(cloaked(hidden.state(),4,human) && !cloaked(hidden.state(),4,computer) && get(hidden,4).hp==310 &&
          !hidden.issue(human,focus,reason),"Cloaked enemy was targetable");
    type(d,6).behavior=Behavior{.support=Support::detector}.id();
    World detector(p,d);
    detector.step();
    check(!cloaked(detector.state(),4,human) && get(detector,4).hp==270,"Detector did not reveal target");
    d = arena(p,{.support=Support::cloak});
    World reveal(p,d);
    check(cloaked(reveal.state(),3,computer),"Initial cloak missing");
    reveal.step();
    check(!cloaked(reveal.state(),3,computer),"Firing did not reveal attacker");
    step(reveal,60);
    check(cloaked(reveal.state(),3,computer),"Cloak failed to return");
    d = arena(p,{.priority=Priority::workers});
    d.starts.push_back({computer,5,{12,10}});
    World workers(p,d), manual(p,d);
    issue(manual,human,focus);
    workers.step(); manual.step();
    check(get(workers,5).hp==170 && get(manual,4).hp==270,"Priority or override ignored");
    d = arena(p,{.stance=Stance::ambush});
    d.starts[3].cell.x=13;
    World ambush(p,d);
    ambush.step();
    check(get(ambush,4).hp==310,"Ambush fired too early");
    issue(ambush,human,focus);
    ambush.step();
    check(get(ambush,4).hp==270,"Ambush ignored manual target");
    d = arena(p,{.stance=Stance::hunt});
    d.starts[3].cell.x=17;
    World hunt(p,d);
    step(hunt,8);
    check(get(hunt,3).cell.x==11 && get(hunt,4).hp==270,"Hunt did not close distance");
    World kite(p,arena(p,{.stance=Stance::kite}));
    step(kite,4);
    check(get(kite,3).cell.x<8,"Skirmisher failed to back away");
    for (auto stance : {Stance::retaliate,Stance::withdraw}) {
        d = arena(p,{.stance=stance});
        d.starts[3].type=8;
        type(d,8).damage=100;
        World w(p,d);
        step(w,2);
        if (stance==Stance::retaliate) {
            check(get(w,3).target==4,"Retaliation failed");
            type(d,8).cooldown=120;
            World auto_fire(p,d), directed(p,d);
            step(auto_fire,81);
            step(directed,5);
            issue(directed,human,focus);
            step(directed,76);
            check(get(auto_fire,3).action==Command::stop && !get(auto_fire,3).target &&
                  get(directed,3).target==4,"Retaliation expiry interrupted an explicit target or retained pursuit");
        }
        else check(get(w,3).destination==Cell{1,1},"Withdrawal failed");
    }
}
void travel() {
    auto p = map();
    for (int y = 0; y < p.height; ++y) p.terrain[p.index({9,y})].tile=Tile::water;
    auto d = arena(p);
    d.starts.resize(3);
    World land(p,d);
    std::string reason;
    check(!land.can_issue(human,{Command::move,3,{9,8}},reason),"Ground unit entered water");
    for (auto mode : {Travel::amphibious,Travel::air}) {
        type(d,6).behavior = Behavior{.travel=mode}.id();
        if (mode==Travel::air) d.starts.push_back({human,2,{10,8}});
        World w(p,d);
        issue(w,human,{Command::move,3,{10,8}});
        step(w,6);
        check(get(w,3).cell==Cell{10,8},"Aircraft or amphibious movement failed");
    }
    d.starts.resize(2);
    d.starts.push_back({human,4,{8,8}});
    d.starts.push_back({human,4,{6,8}});
    d.starts.push_back({human,2,{7,9}});
    d.starts.push_back({human,5,{7,10}});
    d.deposits.push_back({{6,10},150});
    type(d,6).behavior=Behavior{.weapon=Weapon::blast,.travel=Travel::naval}.id();
    type(d,2).behavior=Behavior{.support=Support::industry}.id();
    World ship(p,d), copy(p,d);
    check(!ship.can_issue(human,{Command::train,4,{},6},reason),"Inland factory queued a ship");
    for (auto* game : {&ship,&copy}) {
        issue(*game,human,{Command::train,3,{},6});
        issue(*game,human,{Command::harvest,6,{6,10}});
        step(*game,15);
        check(get(*game,6).cargo==100,"Industry failed to speed loading");
        step(*game,20);
        check(get(*game,7).cell==Cell{9,8},"Industry or ship launch failed");
        check(!game->can_issue(human,{Command::move,7,{10,8}},reason),"Ship allowed on land");
        issue(*game,human,{Command::move,7,{9,16}});
    }
    for (int i=0; i<100; ++i) {
        ship.step(); copy.step();
        check(ship.checksum()==copy.checksum(),"Twin simulations diverged");
    }
    check(get(ship,7).cell==Cell{9,16},"Ship did not reach waypoint");
}
void checkpoints() {
    auto p=map();
    auto d=arena(p,{Weapon::fire,Support::shield});
    d.duel=false;
    d.goal.kind=4;
    d.goal.amount=800;
    auto original=std::make_unique<World>(p,d);
    OrderLog log(*original);
    std::string why;
    check(log.issue(*original,{Command::build,0,{2,1},2},why),"Could not record build order");
    check(!log.issue(*original,{Command::move,4,{12,12}},why),"Illegal order recorded");
    step(*original,9);
    check(log.issue(*original,{Command::move,3,{4,3}},why),"Could not record motion");
    step(*original,2);
    check(log.issue(*original,{Command::move,3,{4,12}},why),"Could not record final-tick order");
    auto bytes=log.checkpoint(*original,why);
    const auto expected=original->checksum();
    check(original->state().progress==11,"Objective progress not tracked");
    Restore trial;
    auto restored=std::make_unique<World>(p,d);
    OrderLog again(*restored);
    auto damaged=bytes;
    damaged[damaged.size()/2]^=8;
    check(!trial.begin(p,d,damaged,why) && !trial.commit(restored,again),"Damaged checkpoint accepted");
    auto changed=d;
    changed.goal.amount++;
    check(!trial.begin(p,changed,bytes,why),"Different objective accepted");
    check(trial.begin(p,d,bytes,why),"Checkpoint did not start");
    check(!trial.commit(restored,again) && restored->state().tick==0,"Published partially reconstructed state");
    while (!trial.ready()) check(trial.advance(why),"Failed to reconstruct checkpoint");
    check(trial.commit(restored,again) && restored->checksum()==expected,"Restore did not match original");
    check(again.checkpoint(*restored,why)==bytes,"Lost accepted order history after restore");
    for (int i=0; i<150; ++i) {
        restored->step(); original->step();
        check(restored->checksum()==original->checksum(),"Continuation diverged after restore");
    }
}
} // namespace

int main() try {
    catalog();
    weapons();
    effects();
    tactics();
    travel();
    checkpoints();
    std::cout << behavior_count << " behavior codes plus classic, targeting, combat, support and movement passed.\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
