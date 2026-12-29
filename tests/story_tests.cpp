#include "model.hpp"
#include "realm.hpp"

#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
using namespace sy;
using namespace sy::realm;

void check(bool ok,const std::string& why) {
    if(!ok)throw std::runtime_error(why);
}
Project blank(int mode) {
    Project p;
    p.width=9; p.height=6;
    p.terrain.resize(p.width*p.height);
    p.scene.emplace().mode=mode;
    return p;
}
Project crossing() {
    auto p=blank(custom);
    for(int y=0;y<p.height;++y)if(y!=2)p.terrain[p.index({4,y})].tile=Tile::water;
    auto& s=*p.scene;
    s.goal="Find the key";
    s.kinds={{"Keeper",leader,1},{"Key",relic,2},{"Switch",resident,3},{"Gate",obstacle,4}};
    s.pieces={{0,{1,2}},{1,{2,1}},{2,{3,3}},{3,{4,2}}};
    s.rules={
        {.event=on_start,.action=say,.text="The bridge is locked."},
        {.event=on_use,.cell={3,3},.compare=equal,.value=0,.action=say,.once=false,.text="Find a key."},
        {.event=on_collect,.kind=1,.action=set_var,.argument=1},
        {.event=on_collect,.compare=equal,.value=1,.action=set_objective,.text="Try the switch"},
        {.event=on_use,.cell={3,3},.compare=equal,.value=1,.action=remove_at,.target={4,2}},
        {.event=on_use,.cell={3,3},.compare=equal,.value=1,.action=add_var,.argument=1,.text="Gate open."},
        {.event=on_enter,.cell={6,2},.kind=0,.compare=at_least,.value=2,.action=win,.text="Across safely."}
    };
    return p;
}
void custom_story() {
    auto p=crossing();
    std::string why;
    check(validate(p,*p.scene,why),why);
    Session play(p);
    check(play.message=="The bridge is locked." && play.objective()=="Find the key","Bad starting event.");
    check(play.interact({3,3}) && play.message=="Find a key." && play.at({4,2})>=0,"Locked switch allowed entry.");
    check(!play.interact({7,2}),"A blocked route was passable.");
    check(play.interact({2,1}) && play.variables[0]==1 && play.objective()=="Try the switch","Rule ordering failed.");
    check(play.interact({3,3}) && play.message=="Gate open." && play.at({4,2})<0,"Gate still blocked.");
    check(play.interact({7,2}) && play.result==1 && play.at({6,2})==0 && play.message=="Across safely.",
          "Script did not interrupt a path on intermediate arrival.");
    check(!play.interact({1,1}),"Game progressed after victory.");
    Session again(p);
    check(!again.variables[0] && again.at({4,2})>=0,"Session state leaked into the document.");
    std::istringstream orders("use 3 3\nuse 2 1\nuse 3 3\nuse 7 2\n");
    std::ostringstream report;
    check(trial(p,orders,report,why),why);
    check(report.str().find("v0=2")!=std::string::npos && report.str().ends_with("outcome=win\n"),"Trial lost rule outcome.");
}
void timers() {
    auto p=blank(custom);
    auto& s=*p.scene;
    s.kinds={{"Player",leader,1},{"Arch",exit_gate,2}};
    s.pieces={{0,{2,2}},{1,{3,2}}};
    s.rules={
        {.event=on_turn,.variable=31,.action=add_var,.argument=1,.once=false},
        {.event=on_turn,.variable=31,.compare=less,.value=5,.action=add_budget,.argument=50},
        {.event=on_turn,.variable=31,.compare=not_equal,.value=1,.action=lose,.text="Too late."},
        {.event=on_turn,.variable=31,.compare=equal,.value=2,.action=win}
    };
    std::string why;
    check(validate(p,s,why),why);
    Session game(p);
    check(game.interact({3,2}) && !game.result,"Custom exit triggered default logic.");
    game.end_turn();
    check(!game.result && game.variables[31]==1 && game.scene.budget==370,"First turn did not apply.");
    game.end_turn();
    check(game.result==-1 && game.variables[31]==2 && game.scene.budget==370 && game.message=="Too late.",
          "Once-only action repeated or terminal action was overridden.");
}
void other_modes() {
    auto p=blank(settlement);
    auto& s=*p.scene;
    s.kinds={{"Hall",hall,2},{"House",home,3}};
    s.pieces={{0,{1,1}}};
    s.rules={
        {.event=on_build,.kind=1,.action=add_var,.argument=1},
        {.event=on_clear,.cell={2,2},.action=add_var,.argument=1},
        {.event=on_turn,.compare=equal,.value=2,.action=win}
    };
    Session town(p);
    check(town.interact({2,2},1) && town.interact({2,2},-2),"Build/clear rejected.");
    town.end_turn();
    check(town.result==1,"Build and clearance events missed.");
    auto a=blank(adventure);
    a.scene->kinds={{"Hero",leader,1},{"Coin",relic,2},{"Exit",exit_gate,3}};
    a.scene->pieces={{0,{1,1}},{1,{2,1}},{2,{3,1}}};
    a.scene->target=1;
    a.scene->rules={{.event=on_collect,.action=set_var,.argument=7}};
    Session party(a);
    check(party.interact({2,1}) && party.variables[0]==7 && party.interact({3,1}) && party.result==1,
          "Adventure failed to combine custom and standard rules.");
    auto b=blank(tactics);
    b.scene->kinds={{"Scout",leader,1},{"Sentry",foe,2,1}};
    b.scene->pieces={{0,{1,1}},{1,{2,1}}};
    b.scene->rules={{.event=on_defeat,.kind=1,.action=lose,.text="You broke the truce."}};
    Session patrol(b);
    check(patrol.interact({2,1}) && patrol.kills==1 && patrol.result==-1,"Defeat event lost precedence.");
}
void io() {
    auto p=crossing();
    auto& s=*p.scene;
    std::string error,word;
    std::stringstream stream;
    s.rules[1].text="Try the \"green\" lever.";
    write(stream,s);
    stream>>word;
    Scene loaded;
    check(word=="scene" && read(stream,loaded,error) && s==loaded,"Story round trip changed rules.");
    auto invalid=stream.str();
    invalid.resize(invalid.find("rule ")+6);
    std::istringstream broken(invalid);
    broken>>word;
    check(!read(broken,loaded,error) && loaded==s,"Failed read overwrote a valid scene.");
    const auto reject=[&](auto change) {
        auto copy=s;
        change(copy);
        error.clear();
        check(!validate(p,copy,error) && !error.empty(),"Malformed rule accepted.");
    };
    reject([](Scene& doc){doc.kinds[0].role=resident;});
    reject([](Scene& doc){doc.rules.resize(max_rules+1);});
    reject([](Scene& doc){doc.rules[1].variable=32;});
    reject([](Scene& doc){doc.rules[1].event=100;});
    reject([](Scene& doc){doc.rules[1].cell={-1,1};});
    reject([](Scene& doc){doc.rules[1].kind=90;});
    reject([](Scene& doc){doc.rules[4].target={15,1};});
    reject([](Scene& doc){doc.rules[1].text=std::string(129,'x');});
    s.rules.clear();s.goal.clear();s.mode=adventure;
    std::stringstream old;
    write(old,s);
    old>>word;
    check(old.str().starts_with("scene 1 ") && read(old,loaded,error) && loaded==s,"Legacy scene format changed.");
}
}
int main() try {
    custom_story(); timers(); other_modes(); io();
    std::cout<<"Story events, custom progression, legacy compatibility and validation passed.\n";
    return 0;
} catch(const std::exception& ex) {
    std::cerr<<ex.what()<<'\n';
    return 1;
}
