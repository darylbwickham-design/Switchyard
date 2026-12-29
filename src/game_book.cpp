#include "game_book.hpp"
#include "content.hpp"
#include "rts_behaviors.hpp"
#include "rts_playtest.hpp"
#include "landscape.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <chrono>
#include <iomanip>

namespace sy::book {
namespace fs=std::filesystem;
namespace {
unsigned noise(int x,int y,int seed) {
    unsigned v=unsigned(x)*214013u+unsigned(y)*2531011u+unsigned(seed)*751873u;
    v=(v^(v>>15))*2246822519u;return v^(v>>13);
}
void coat(Project& p,int x,int y,int group) {
    if(!p.contains({x,y}))return;
    auto id=std::uint16_t(1+group*64+(noise(x,y,group)%64));
    p.terrain[p.index({x,y})]={land::surface_tile(id),0,false,id};
}
void district(Project& p,int x,int y,int w,int h,int mat) {
    for(int j=y;j<y+h;++j)for(int i=x;i<x+w;++i)coat(p,i,j,mat);
}
void landscape(Project& p,int biome,int stage) {
    for(int y=0;y<p.height;++y)for(int x=0;x<p.width;++x){
        const auto n=noise(x,y,stage);
        double field=std::sin(.31*x+.17*y+stage)+std::cos(.34*y-.11*x)+.25*std::cos(.9*x+.7*y);
        int group=biome==0 ? (field>1.1?1:field<-.9?5:field<-.5?2:0) :
            biome==1 ? (field>1.1?18:field<-.75?10:9) :
            (field>1.15?14:field<-.8?12:field<-.45?17:13);
        if(n%37==0&&biome==2)group=14;
        coat(p,x,y,group);
        if(x<2+int(1.4*std::sin(.4*y)) || y<2+int(1.3*std::cos(.4*x))) {
            coat(p,x,y,biome==0?5:biome==1?11:6);
            p.terrain[p.index({x,y})].elevation=2;
        }
    }
}
void battle(Project& p,int stage) {
    using enum rts::Role;
    p.title=std::array{"Glass Divide","The Ice Locks","Port Sable","Crown Ridge"}[stage%4];
    auto& d=p.skirmish.emplace();
    d=rts::defaults(p);d.starts.clear();d.deposits.clear();
    d.factions={rts::Faction{"Northstar Union",1750},rts::Faction{"Red Basin",1200}};
    d.attack_group=5;d.build_radius=8;
    d.types[0].art=3185;d.types[0].behavior=48;
    d.types[1].power=80;d.types[2].behavior=96;
    d.types[5].behavior=2;d.types[5].art=138;
    d.types[6].behavior=5;d.types[7].behavior=13;
    d.types.push_back({9,"Skylark",fighter,330,180,190,46,6,19,14,0,-1,4,2,1636,6048+4});
    d.types.push_back({10,"Field medic",fighter,200,90,250,25,4,7,19,0,-1,4,0,2590,24});
    d.types.push_back({11,"Marshcat",fighter,235,135,300,28,5,20,15,0,-1,4,0,345,18144+3});
    d.types.push_back({12,"Longbow",fighter,370,175,200,18,9,31,25,0,-1,4,3,1500,10+432});
    d.types.push_back({13,"Vanguard",fighter,285,115,285,26,5,16,12,0,0,4,0,1125,72+6});
    d.types.push_back({14,"Nightwatch",fighter,300,115,215,28,6,19,14,0,1,4,0,2803,36+5});
    d.types.push_back({15,"Breakwater",fighter,300,125,310,27,6,22,17,0,-1,4,0,2269,12096+1});
    int cy=p.height/2,cx=p.width/2;
    bool ocean=stage==2;
    for(int x=0;x<p.width;++x) for(int y=0;y<p.height;++y){
        if(std::abs(y-cy)<2||std::abs(y-cy-9)==0)coat(p,x,y,stage==1?29:24);
        if(ocean&&y>=cy+4)coat(p,x,y,y<cy+7?45:42);
        if(!ocean&&std::abs(cx-x+int(2*std::sin(y*.28)))<=2){
            coat(p,x,y,(std::abs(y-cy)<2||std::abs(y-cy-9)<2||std::abs(y-cy+10)<2)?26:(stage==1?46:45));
        }
    }
    for(int s:{0,1}){
        auto at=[&](int x,int y){return Cell{s?p.width-1-x:x,cy+y};};
        auto place=[&](rts::Id t,int x,int y){d.starts.push_back({s,t,at(x,y)});};
        district(p,s?p.width-18:7,cy-8,11,12,ocean?37:34);
        for(int y=-8;y<=3;++y)coat(p,at(12,y).x,cy+y,24);
        district(p,s?p.width-18:7,cy-1,11,2,24);
        place(1,10,-3);place(2,8,-6);place(2,12,-6);place(3,15,-6);place(4,15,2);
        place(7,18,-4);place(7,18,2);place(5,17,-6);place(6,17,0);place(6,16,-1);place(8,19,0);
        place(9,10,2);place(10,16,-3);place(11,19,-2);place(12,13,0);
        if(ocean){place(15,16,6);place(15,12,8);place(15,21,8);}
        for(Cell pos:{at(19,-7),at(20,-8),at(20,-6),at(21,-7),at(22,-9),at(8,-10)})d.deposits.push_back({pos,3500});
    }
    if(stage==0)d.goal={2,{},3,1100,4500,0};
    if(stage==1)d.goal={1,{cx,cy},4,160,6000,0};
    if(stage==2)d.goal={4,{},3,1400,2400,0};
    if(stage==3)d.goal={5,{},3,1,0,4};
}
// Every effect in this puzzle lives in the same rule list that Studio edits.
// No hard-coded gate, switch, collectible or win logic is needed in the player.
void beacon(Project& p,int stage) {
    using namespace realm;
    auto& s=p.scene.emplace();s.mode=custom;
    p.title=std::array{"Low Tide","Twin Lanterns","A Light in Winter"}[stage%3];
    const int crossing=std::array{18,15,20}[stage%3];
    s.goal=stage?"Find both brass keys":"Find the brass key";
    s.target=stage?2:1;s.budget=0;
    for(int y=0;y<p.height;y++) for(int x=0;x<p.width;x++){
        const double shore=std::sin(y*.6+stage);
        const auto main=std::hypot((x-14.0)/1.15,y-18.);
        const auto cape=std::hypot((x-32.)/.94,y-crossing);
        const double distance=std::min(main-9.4-shore, cape-7.4+shore);
        if(distance>0)coat(p,x,y,distance>2.7?42:stage==2?46:45);
        else if(distance>-1.3)coat(p,x,y,stage==2?11:1);
        if(y==crossing&&x>=11&&x<34)coat(p,x,y,x>21&&x<28?26:stage==2?29:27);
    }
    district(p,12,13,2,10,26);
    district(p,17,16,5,6,35);
    district(p,31,crossing-2,4,5,40);
    s.kinds={{"Nia",leader,3070,100,1,0,1,"Cartographer of the western islands."},
        {"Keeper",resident,3071,100,1,0,1,stage==2?"If you have both keys, bring them here to cut a seal.":stage?"Two keys. One above the road, one below.":"Look for the chest north of the road. The sluice wheel is beside the crossing."},
        {"Brass key",relic,4653,1,1,0,1,"You found a brass key."},
        {"Sluice wheel",resident,4728,1,1,0,1,"The lock is cold."},
        {"Floodgate",obstacle,3653,1,1,0,1,"The sluice gate blocks the causeway."},
        {"Lighthouse",exit_gate,4605,1,1,0,1,"The lens catches the first light."},
        {"Boat shed",obstacle,4152},{"Lantern house",obstacle,4145},
        {"Breakwater",obstacle,4676},{"Grove",obstacle,stage==2?4626:4633},
        {"Mill",obstacle,4124},{"Garden",obstacle,4641}};
    auto place=[&](int k,int x,int y,int h=0){
        if(p.terrain[p.index({x,y})].tile==Tile::water)coat(p,x,y,stage==2?9:13);
        s.pieces.push_back({k,{x,y},0,h});
    };
    place(0,12,18);place(1,14,17);place(2,stage==1?10:16,12);
    if(stage)place(2,stage==1?18:10,23);
    place(3,21,crossing-1);place(4,25,crossing);place(5,33,crossing);
    place(6,8,17);place(7,15,21,2);place(10,19,13);place(7,30,crossing+3,4);
    place(8,31,crossing-4);place(6,36,crossing+1,4);
    for(auto c:{Cell{9,14},Cell{12,11},Cell{7,20},Cell{16,24},Cell{19,22},Cell{34,crossing-4},Cell{32,crossing+5}})
        place(9,c.x,c.y,c.x%8);
    place(11,17,16);place(11,11,22);place(11,18,17);
    auto rule=[&](int event,int type,int op,int compareTo,int effect,int value,std::string line,bool once=true){
        s.rules.push_back({event,{-1,-1},type,0,op,compareTo,effect,value,{25,crossing},once,std::move(line)});
    };
    const int keys=stage?2:1,unlock=stage==2?3:keys;
    rule(on_start,-1,always,0,say,0,"Ask the keeper beside the road how to cross the inlet.");
    rule(on_collect,2,always,0,add_var,1,"A brass key. Check the keeper's instructions.",false);
    rule(on_collect,2,equal,keys,set_objective,0,stage==2?"Bring both keys to the keeper":"Turn the sluice wheel");
    if(stage==2){
        rule(on_use,1,equal,2,set_var,3,"The keeper cuts a seal for your keys.");
        rule(on_use,1,equal,3,set_objective,0,"Turn the sluice wheel");
    }
    rule(on_use,3,less,unlock,say,0,stage==2?"A seal is missing. Ask the keeper.":"The wheel is locked. Find the missing key.",false);
    rule(on_use,3,at_least,unlock,remove_at,0,"The sluice opens. Follow the causeway east.");
    rule(on_use,3,at_least,unlock,set_objective,0,"Light the beacon across the inlet");
    // An optional conversation in the first chapter is rewarded in later chapters.
    if(!stage)s.rules.push_back({on_use,{-1,-1},1,16,always,0,set_var,1,{},true,"Look north for the brass key. Take my guild token for the next island."});
    else s.rules.push_back({on_use,{-1,-1},1,16,equal,1,add_budget,50,{},true,
        stage==2?"Your guild token is worth 50 coins. Bring me both keys for a seal.":"Your guild token is worth 50 coins. Look above and below the road."});
    rule(on_use,5,at_least,unlock,win,0,"A beam of light sweeps the channel.");
}
void other(Project& p,int mode,int stage) {
    using namespace realm;
    auto& s=p.scene.emplace();s.mode=mode;
    const int y0=18;
    for(int y=0;y<p.height;++y) for(int x=0;x<p.width;++x){
        const auto curve=int(2.5*std::cos(y*.2+stage));
        if(y==y0||x==17||y==10||y==26)coat(p,x,y,mode==settlement?27:25);
        if(std::abs(x-29-curve)<3)coat(p,x,y,(y==y0||y==10||y==26)?26:mode==tactics?46:44);
    }
    const auto put=[&](int k,int x,int y,int dir=0) {
        if(p.terrain[p.index({x,y})].tile==Tile::water)coat(p,x,y,26);
        s.pieces.push_back({k,{x,y},0,dir});
    };
    if(mode==settlement){
        p.title=std::array{"Founders Bend","The Orchard","Winter Quay"}[stage%3];
        s.kinds={{"Council hall",hall,4135,500,30,0,1,"Pays 30 coins per month."},
                 {"Cottages",home,4153,245,8,55,1,"Housing for eight people."},
                 {"Orchard",orchard,4152,170,12,70,1,"Feeds twelve residents."},
                 {"Timber mill",mill,4188,230,18,85,1,"Earns eighteen coins per month."},
                 {"Lantern park",garden,4641,230,12,40,1,"Raises the resident limit by twelve."},
                 {"Market",market,4174,230,35,110,1,"Earns up to 35 coins from trade."}};
        s.budget=520;s.target=24+stage*8;s.limit=18;
        put(0,17,17);put(1,14,15);put(2,14,20);put(3,21,20);put(4,20,15);
        for(auto v:{Cell{13,15},Cell{17,17},Cell{20,15},Cell{21,20}})district(p,v.x-1,v.y-1,3,3,35);
    }else{
        p.title=mode==adventure?std::array{"The Surveyor","The Red Cairns","Final Ascent"}[stage%3]:
              std::array{"The Cut","White Silence","Last Watch"}[stage%3];
        s.kinds={{"Ari",leader,2682,170,52,0,4,"Surveyor of the north road."},
                 {"Miro",companion,2744,145,44,0,5,"Scout and field guide."},
                 {"Sentry",foe,2718,85+10*stage,21,25,3,"A guard blocks the path."},
                 {"Sunstone",relic,3588,1,1,35,1,"Warm amber shows the next landmark."},
                 {"The keeper",resident,2641,110,10,0,1,"Follow the east road. The final stone lies across the river."},
                 {"Signal gate",exit_gate,4678,500,1,0,1,"The passage opens."},
                 {"Outpost",obstacle,4181,500,1,0,1,""},
                 {"Rest camp",spring,4656,10,80,0,1,"You recover 80 health."}};
        s.budget=0;s.limit=20;
        if(mode==adventure){
            put(0,13,18);put(1,12,18);put(4,16,17);put(3,17,12);put(3,23,20);put(3,34,17);
            put(5,38,18);put(2,23,19);put(7,17,21);put(6,14,14);put(6,20,15);put(6,36,15);
        }else{
            auto third=s.kinds[1];third.name="Cass";third.model=2833;third.line="Rifle specialist of the high pass.";s.kinds.push_back(third);
            put(0,15,18);put(1,15,20);put(8,14,16);put(2,20,18,4);put(2,21,20,4);put(2,22,16,5);
            put(7,17,21);put(6,18,14);put(6,22,22);put(6,16,23);
            district(p,13,15,12,1,37);
        }
    }
}
StarterMap empty_level(int w,int h) {
    auto a=make_starter(Starter::blank);
    auto& p=a.project;p.title="First steps";p.width=w;p.height=h;
    p.terrain.assign(w*h,Terrain{Tile::grass});
    auto& s=p.scene.emplace();
    s.mode=realm::custom;s.budget=0;s.goal="Reach the marker";
    s.kinds={{"Player",realm::leader,3070},{"Marker",realm::exit_gate,4678},
             {"Character",realm::resident,3071},{"Scenery",realm::obstacle,4124},
             {"Pickup",realm::relic,4653}};
    s.pieces={{0,{w/2-2,h/2}},{1,{w/2+2,h/2}}};
    realm::Rule r;r.event=realm::on_use;r.kind=1;r.action=realm::win;r.text="Destination reached.";
    s.rules.push_back(r);
    return a;
}
bool blank_dimensions(int w,int h,std::string& error) {
    if(w>=6 && h>=6 && w<=max_map_size && h<=max_map_size)return true;
    error="Choose a blank level between 6 and 256 cells on each side.";return false;
}
std::string synopsis(int mode,int stage){
    if(mode==5)return "Select the marker to reach it. Edit the objects and story rules to replace this goal.";
    if(mode==realm::custom)return std::array{"A merchant fleet is waiting in the mist. Find the brass key, turn the sluice wheel and reach the lighthouse.",
        "Two lanterns vanished during the storm. Search both shores of the village for keys to unlock the crossing.",
        "The old wheel will only accept a keeper's seal. Find the buried keys and get the seal before you leave."}[stage%3];
    if(mode==1)return "Bring the three sunstones to the signal gate. The keeper knows where the old road crosses the water.";
    if(mode==2)return "Establish a settlement before the charter expires. Balance homes, food and public parks. The workshop and market pay monthly.";
    if(mode==3)return "Lead the three scouts through the pass. Movement costs one action per cell, and firing costs two. Defeat every patrol.";
    return std::array{"Fund the expedition. Deliver 1,100 ore credits. Select your hauler and right-click the amber field.",
                      "Secure the central crossing for eight uninterrupted seconds. Keep rival units outside the marked zone.",
                      "Protect the harbor for seventy seconds. Use ships to flank the land approach and aircraft to cover the bay.",
                      "Destroy the rival assembly bays or command posts. Strike the power stations to stall their production."}[stage%4];
}
bool store_level(const fs::path& root,CampaignMission& m,const StarterMap& map,std::string& error){
    m.title=map.project.title;
    auto file=root/m.project,look=file;
    look.replace_extension(".sylook");
    return save_project(map.project,file,error)&&save_look(look,map.look,error);
}
std::string unique(){return std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());}
}
StarterMap level(int mode,int stage){
    auto a=make_starter(Starter::blank);
    auto& p=a.project;
    p.width=mode?48:68+stage*4;p.height=mode?36:48;
    p.terrain.assign(p.width*p.height,{});
    const int biome=mode==realm::custom ? (stage==2?1:2) :mode==3 ? 1:mode==2 ? (stage==2?1:2):mode==1?(stage==1?0:stage==2?1:2):stage==1?1:stage==2?2:0;
    a.look=look_preset(biome==0?LookPreset::desert_mesa:biome==1?LookPreset::alpine_pass:LookPreset::neutral_plain);
    landscape(p,biome,stage);
    if(mode==realm::custom)beacon(p,stage);
    else if(mode)other(p,mode,stage);
    else battle(p,stage);
    return a;
}
bool create(const fs::path& folder,int mode,const std::string& title,std::string& error,int width,int height){
    if(mode==6&&!blank_dimensions(width,height,error))return false;
    if(mode<0||mode>6||!valid_project_title(title)){error="Choose a valid game name and template.";return false;}
    std::error_code ec;
    if(!fs::create_directories(folder,ec)){error="Choose an unused folder in a writable location.";return false;}
    Campaign c;
    c.title=title;c.entry="chapter1";c.id="game-"+unique();c.menu="title.symenu";
    int n=mode==6?1:mode==0?4:mode==4?5:3;
    for(int i=0;i<n;++i){
        auto id="chapter"+std::to_string(i+1);
        int genre=mode==4?std::array{1,2,3,0,0}[i]:mode==5?realm::custom:mode==6?5:mode;
        int stage=mode==4?std::array{0,1,1,0,3}[i]:i;
        auto a=genre==5?empty_level(width,height):level(genre,stage);
        CampaignMission m{id,a.project.title,synopsis(genre,stage),id+".syd"};
        m.on_win=i<n-1?"chapter"+std::to_string(i+2):"";
        m.on_loss=id;
        if(mode==0&&i==1)m.on_loss="chapter1";
        if(!store_level(folder,m,a,error))return false;
        c.missions.push_back(m);
    }
    auto menu=default_menu(title);
    auto& screen=menu.screens[0];screen.background=0x0c1d25;
    screen.items[0].font_size=48;screen.items[0].ink=0xf5f0d9;
    screen.items[1].text=mode==4?"A journey in five chapters":modes[mode];
    screen.items[2].text="New game";screen.items[2].fill=0x14776b;
    screen.items[3]=screen.items[4];screen.items[4]=screen.items.back();
    for(int i=2;i<5;++i){auto& b=screen.items[i];b.x=60;b.y=206+(i-2)*73;b.width=290;b.height=54;b.font_size=19;}
    screen.items.resize(5);
    return save_menu(folder/c.menu,menu,error)&&validate_campaign_files(c,folder,error)&&save_campaign(c,folder/"game.sycampaign",error);
}
bool append(Campaign& c,const fs::path& file,int mode,std::string& error,int width,int height) {
    if(mode==5&&!blank_dimensions(width,height,error))return false;
    if(mode<0||mode>5||c.missions.size()>=64){error="A game supports up to 64 levels.";return false;}
    auto draft=c;
    auto id="level"+unique();
    auto a=mode==5?empty_level(width,height):level(mode,0);
    CampaignMission m{id,a.project.title,synopsis(mode,0),id+".syd"};
    m.on_loss=id;
    if(!draft.missions.empty() && draft.missions.back().on_win.empty())draft.missions.back().on_win=id;
    if(!store_level(file.parent_path(),m,a,error))return false;
    draft.missions.push_back(m);
    if(!save_campaign(draft,file,error))return false;
    c=std::move(draft);return true;
}
bool share(Campaign& c,const fs::path& file,const Project& source,std::string& error) {
    auto draft=c;int changed=0;
    const auto base=file.parent_path();
    std::string tag="roster"+unique();
    for(auto& m:draft.missions){
        CampaignProject asset;
        if(!load_campaign_project(c,base,m.id,asset,error))return false;
        auto& p=asset.project;
        if(source.skirmish && p.skirmish) {
            p.skirmish->types=source.skirmish->types;
            for(int i=0;i<2;++i)p.skirmish->factions[i].name=source.skirmish->factions[i].name;
        }else if(source.scene && p.scene && source.scene->mode==p.scene->mode){
            p.scene->kinds=source.scene->kinds;
        }else continue;
        if(!validate(p,error)){error=m.title+"  /  "+error;return false;}
        if(p==source)continue;
        m.project=tag+"-"+std::to_string(++changed)+".syd";
        auto newfile=base/m.project;
        if(!save_project(p,newfile,error))return false;
        for(auto ext:{".sylook",".symenu",".sysprites"}){
            auto from=asset.file,to=newfile;from.replace_extension(ext);to.replace_extension(ext);
            std::error_code ec;
            if(fs::is_regular_file(from)&&!fs::copy_file(from,to,ec)){error="Unable to copy level assets.";return false;}
        }
    }
    if(!validate_campaign_files(draft,base,error)||!save_campaign(draft,file,error))return false;
    c=std::move(draft);return true;
}
bool play_book(const Campaign& c,const fs::path& root,std::istream& in,std::ostream& out,std::string& error){
    auto progress=start_campaign(c);
    for(int step=0;step<128 && !progress.ended;++step){
        std::string key,id,line;
        if(!(in>>key>>id)||key!="level"||id!=progress.mission){error="Expected level "+progress.mission;return false;}
        std::getline(in,line);
        CampaignProject assets;
        if(!load_campaign_project(c,root,id,assets,error))return false;
        std::stringstream orders,report;
        while(std::getline(in,line)&&line!="finish")orders<<line<<'\n';
        if(line!="finish"){error="Missing finish marker.";return false;}
        auto& p=assets.project;
        if(p.scene){if(!realm::trial(p,orders,report,error,&progress.memory))return false;}
        else if(p.skirmish){if(!rts::run_trial(p,orders,report,error))return false;}
        else{error="Use the tactical test driver for this level.";return false;}
        auto text=report.str();
        out<<id<<"  "<<p.title<<'\n'<<text;
        auto outcome=text.rfind("outcome=");
        if(outcome==std::string::npos || text.compare(outcome,15,"outcome=playing")==0){error="Level still in progress.";return false;}
        if(!finish_campaign_mission(c,progress,text.compare(outcome,11,"outcome=win")==0,error))return false;
    }
    if(!progress.ended){error="Too many chapters.";return false;}
    std::string extra;
    if(in>>extra){error="Trailing level data.";return false;}
    out<<"campaign="<<(progress.victory?"victory":"defeat")<<'\n';return out.good();
}
}
