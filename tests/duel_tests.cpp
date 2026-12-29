#include "duel.hpp"
#include "group_orders.hpp"
#include "rts_behaviors.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
using namespace sy::rts;
using namespace std::chrono_literals;
void require(bool ok, const std::string& reason) {
    if (!ok) throw std::runtime_error(reason);
}
sy::Project map() {
    sy::Project p;
    p.width=32; p.height=20;
    p.terrain.resize(p.width*p.height);
    for (int y=0; y<p.height; ++y) p.terrain[p.index({11,y})].tile=sy::Tile::water;
    return p;
}
Definition setup(const sy::Project& p) {
    auto d = defaults(p);
    d.duel = true;
    d.fog = false;
    d.starts = {{human,1,{2,5}},{computer,1,{26,10}},{human,5,{3,5}},{computer,5,{25,10}},
                {computer,2,{26,9}},{computer,4,{27,9}},{computer,6,{23,10}},{computer,8,{11,4}}};
    d.deposits = {{{4,5},500},{{24,10},500}};
    std::ranges::find(d.types,6u,&Type::id)->behavior=Behavior{.weapon=Weapon::chain,.travel=Travel::air}.id();
    std::ranges::find(d.types,8u,&Type::id)->behavior=Behavior{.travel=Travel::naval}.id();
    return d;
}
template<class Test>
void until(Test test, const char* failure) {
    auto deadline = std::chrono::steady_clock::now()+5s;
    while (!test()) {
        require(std::chrono::steady_clock::now()<deadline,failure);
        std::this_thread::sleep_for(1ms);
    }
}
void formation() {
    const auto p = map();
    const auto d = setup(p);
    World game(p,d);
    const std::array<Id,5> ids{8,3,4,7,4};
    auto slots=sy::plan_skirmish_move(p,d,game.state(),ids,{12,13},computer);
    require(slots.size()==3 && slots.front().actor==4,"Mixed formation ownership failed");
    for (const auto& slot : slots) {
        require(std::ranges::count(slots,slot.destination,&sy::FormationOrder::destination)==1,"Duplicate formation cell");
        std::string why;
        require(game.issue(computer,{Command::move,slot.actor,slot.destination},why),why);
    }
    for (int step=0; step<300; ++step) game.step();
    for (const auto& slot : slots) {
        auto e = std::ranges::find(game.state().entities,slot.actor,&Entity::id);
        require(e!=game.state().entities.end() && e->cell==slot.destination,"Mixed formation failed to arrive");
    }
}
void loopback() {
    auto p = map();
    auto d = setup(p);
    World a(p,d), b(p,d);
    Duel host, guest;
    require(host.open(true,a,"127.0.0.1",0),host.status());
    require(guest.open(false,b,"127.0.0.1",host.port()),guest.status());
    until([&] {
        require(host.poll(),host.status());
        require(guest.poll(),guest.status());
        return host.running() && guest.running();
    },"Duel handshake timeout");
    const auto tick = [&] {
        require(guest.poll(),guest.status());
        require(host.poll(),host.status());
        require(host.advance(a),host.status());
        until([&] { require(guest.poll(),guest.status()); return guest.advance(b); },"Missing authoritative tick");
        require(a.checksum()==b.checksum(),"Duel checksums differ");
    };
    std::string why;
    require(!guest.submit({Command::move,3,{5,5}},why),"Guest can command host unit");
    require(!host.submit({Command::train,6,{},6},why),"Host can spend guest credits");
    require(host.submit({Command::harvest,3,{4,5}},why),why);
    require(guest.submit({Command::harvest,4,{24,10}},why),why);
    require(guest.submit({Command::train,6,{},6},why),why);
    require(host.submit({Command::build,0,{2,6},2},why),why);
    // Both previews pass. The host commits only the first legal build.
    require(host.submit({Command::build,0,{2,6},2},why),why);
    for (int i=0; i<5; ++i) tick();
    require(a.state().sides[0].credits==760 && a.state().sides[1].credits==780,"Orders lost or double-spent");
    require(guest.submit({Command::cancel,6},why),why);
    require(guest.submit({Command::move,7,{19,10}},why),why);
    for (int i=0; i<45; ++i) tick();
    require(a.state().sides[0].harvested==100 && a.state().sides[1].harvested==100 &&
            a.state().sides[1].credits==1000,"Guest refund or harvest failed");
    require(guest.submit({Command::stop,7},why),why);
    require(guest.submit({Command::attack,7,{},1},why),why);
    require(guest.poll(),guest.status());
    for (int i=0; i<12; ++i) {
        require(host.poll(),host.status());
        require(host.advance(a),host.status());
    }
    until([&] {
        require(guest.poll(),guest.status());
        while (guest.advance(b)) {}
        return b.state().tick==a.state().tick;
    },"Guest did not drain batched ticks");
    require(a.checksum()==b.checksum() && b.state().entities[6].target==1,"Attack command lost");
    // A local change outside the ordered stream must terminate the guest.
    require(b.issue(computer,{Command::stop,7},why),why);
    require(host.advance(a),host.status());
    until([&] { guest.poll(); guest.advance(b); return !guest.running(); },"Divergence not caught");
    require(guest.status().find("diverged")!=std::string::npos,"Missing divergence diagnostic");
}
void mismatch() {
    auto p = map();
    auto d = setup(p);
    World a(p,d);
    d.types.back().damage++;
    World b(p,d);
    Duel host, guest;
    require(host.open(true,a,"127.0.0.1",0),host.status());
    require(guest.open(false,b,"127.0.0.1",host.port()),guest.status());
    until([&] { require(host.poll(),host.status()); return !guest.poll(); },"Different projects connected");
    require(!host.running() && !guest.running(),"Mismatch started duel");
}
} // namespace
int main() try {
    formation(); loopback(); mismatch();
    std::cout << "Mixed formations, loopback orders, batched ticks, mismatch and divergence checks passed.\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
