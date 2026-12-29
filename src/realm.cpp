#include "realm.hpp"
#include "content.hpp"
#include <algorithm>
#include <array>
#include <iomanip>
#include <sstream>

namespace sy::realm {
namespace {
int dist(Cell a, Cell b) {return std::abs(a.x-b.x)+std::abs(a.y-b.y);}
const char* modes[]={"Tactical","Party adventure","Settlement","Turn-based tactics","Custom"};
const char* triggers[]={"Level start","Use object","Enter cell","Build","End turn","Defeat","Collect","Clear site"};
const char* compares[]={"Always","Equal","Not equal","Less than","At least"};
const char* effects[]={"Message","Set variable","Add to variable","Win","Lose","Remove object","Set objective","Add to budget"};
const char* roles[]={"Leader","Companion","Enemy","Collectible","Resident","Exit","Scenery","Town hall",
    "Residence","Farm","Workshop","Park","Market","Healing spring"};
bool allied(int r){return r==leader||r==companion;}
}
const char* name(int mode){return mode>=1 && mode<=custom ? modes[mode] : modes[0];}
const char* trigger_name(int i){return i>=0 && i<=on_clear ? triggers[i] : "Unknown";}
const char* compare_name(int i){return i>=0 && i<=at_least ? compares[i] : "Unknown";}
const char* effect_name(int i){return i>=0 && i<=add_budget ? effects[i] : "Unknown";}
const char* role(int id){return id>=0 && id<=spring ? roles[id] : "Unknown";}
bool validate(const Project& p,const Scene& s,std::string& error) {
    const auto fail=[&](const char* text){error=text;return false;};
    if(p.skirmish||p.mission||!p.placements.empty()||!p.waves.empty())
        return fail("Keep tactical placements and other modes in a separate level.");
    if(s.mode<1||s.mode>custom||s.target<1||s.target>100000||s.budget<0||s.budget>1000000||s.limit<1||s.limit>10000||
       s.kinds.empty()||s.kinds.size()>256||s.pieces.size()>4096) return fail("Check the level settings, type count and object count.");
    if(s.rules.size()>max_rules || (!s.goal.empty()&&!valid_project_title(s.goal)))
        return fail("Use up to 256 rules and an objective of up to 128 UTF-8 bytes.");
    for(std::size_t i=0;i<s.rules.size();++i) {
        const auto& r=s.rules[i];
        const auto bad=[&](const char* reason){error="Rule "+std::to_string(i+1)+" "+reason;return false;};
        if(r.event<on_start||r.event>on_clear||r.compare<always||r.compare>at_least||r.action<say||r.action>add_budget)
            return bad("has an unknown event, comparison or effect.");
        if(r.cell!=Cell{-1,-1}&&!p.contains(r.cell))return bad("needs an event cell inside the map or -1,-1 for any cell.");
        if(r.kind < -1 || r.kind>=int(s.kinds.size()))return bad("references an unknown object kind.");
        if(r.action==remove_at&&!p.contains(r.target))return bad("has a removal target outside the map.");
        if(r.variable<0||r.variable>=variable_count||r.value<-1000000||r.value>1000000||
           r.argument<-1000000||r.argument>1000000)
            return bad("needs a variable from 0 to 31 and values between -1000000 and 1000000.");
        if((r.action==set_objective&&r.text.empty())||(!r.text.empty()&&!valid_project_title(r.text)))
            return bad("needs valid text of up to 128 UTF-8 bytes.");
    }
    for(auto& k:s.kinds) if(!valid_project_title(k.name)||k.role<0||k.role>spring||k.hp<1||k.hp>10000||
        k.strength<1||k.strength>1000||k.range<1||k.range>64||k.cost<0||k.cost>100000||k.model<1||k.model>5120||
        (!k.line.empty()&&!valid_project_title(k.line))) return fail("Check object models, names, dialogue and values.");
    std::vector<bool> used(p.terrain.size());
    int counts[14]{};
    for(auto& item:s.pieces){
        if(item.kind<0||item.kind>=int(s.kinds.size())||!p.contains(item.cell)||used[p.index(item.cell)]||
           p.terrain[p.index(item.cell)].tile==Tile::water||item.heading<0||item.heading>7) return fail("Use one object per dry cell inside the map.");
        used[p.index(item.cell)]=true;
        ++counts[s.kinds[item.kind].role];
    }
    if(s.mode==settlement) return counts[hall]>0||fail("Place a town hall.");
    if(!counts[leader]) return fail("Place the party leader.");
    if(s.mode==adventure && (!counts[exit_gate] || counts[relic]<s.target)) return fail("Add an exit and enough collectibles for the quest.");
    return s.mode!=tactics||counts[foe]>0||fail("Deploy an opposing unit.");
}
void write(std::ostream& out,const Scene& s){
    const bool extended=s.mode==custom || !s.rules.empty() || !s.goal.empty();
    out<<"scene "<<(extended?2:1)<<' '<<s.mode<<' '<<s.target<<' '<<s.budget<<' '<<s.limit<<' '<<s.kinds.size()<<' '<<s.pieces.size()<<'\n';
    for(auto& k:s.kinds) out<<std::quoted(k.name)<<' '<<k.role<<' '<<k.model<<' '<<k.hp<<' '<<k.strength<<' '<<k.cost<<' '<<k.range<<' '<<std::quoted(k.line)<<'\n';
    for(auto& item:s.pieces) out<<item.kind<<' '<<item.cell.x<<' '<<item.cell.y<<' '<<item.heading<<'\n';
    if (!extended) return;
    out<<"story "<<s.rules.size()<<' '<<std::quoted(s.goal)<<'\n';
    for(const auto& r:s.rules)
        out<<"rule "<<r.event<<' '<<r.cell.x<<' '<<r.cell.y<<' '<<r.kind<<' '<<r.variable<<' '<<r.compare<<' '
           <<r.value<<' '<<r.action<<' '<<r.argument<<' '<<r.target.x<<' '<<r.target.y<<' '<<int(r.once)<<' '
           <<std::quoted(r.text)<<'\n';
}
bool read(std::istream& in,Scene& output,std::string& error){
    Scene s;
    int n{},m{},v{};
    if(!(in>>v>>s.mode>>s.target>>s.budget>>s.limit>>n>>m)||(v!=1&&v!=2)||n<1||n>256||m<1||m>4096){
        error="Invalid scene header."; return false;
    }
    s.kinds.resize(n);s.pieces.resize(m);
    for(auto& k:s.kinds) in>>std::quoted(k.name)>>k.role>>k.model>>k.hp>>k.strength>>k.cost>>k.range>>std::quoted(k.line);
    for(auto& item:s.pieces) in>>item.kind>>item.cell.x>>item.cell.y>>item.heading;
    if(!in){error="Incomplete scene.";return false;}
    if(v==2) {
        std::string word;
        int count{};
        if(!(in>>word>>count>>std::quoted(s.goal))||word!="story"||count<0||count>max_rules) {
            error="Invalid story header or rule count.";return false;
        }
        s.rules.resize(count);
        for(int i=0;i<count;++i) {
            auto& r=s.rules[i];int once{};
            if(!(in>>word>>r.event>>r.cell.x>>r.cell.y>>r.kind>>r.variable>>r.compare>>r.value>>
                r.action>>r.argument>>r.target.x>>r.target.y>>once>>std::quoted(r.text))||
                word!="rule"||(once!=0&&once!=1)) {
                error="Invalid or incomplete story rule "+std::to_string(i+1)+".";return false;
            }
            r.once=once!=0;
        }
    }
    output=std::move(s);
    return true;
}
Session::Session(const Project& p,const CampaignMemory* memory):map(p),scene(*p.scene){
    if(memory)std::ranges::copy(*memory,variables.begin()+first_campaign_variable);
    for(int i=0;i<int(scene.pieces.size());++i){
        scene.pieces[i].hp=type(i).hp;
        if(type(i).role==(scene.mode==settlement ? hall:leader))active=i;
    }
    census();
    goal=scene.goal;
    message=scene.mode==settlement ? "Choose a building and place it near town." :
        scene.mode==custom ? (goal.empty() ? "Move and interact with objects." : goal) :
        scene.mode==adventure ? "Find the relics and reach the exit. Talk to residents for clues." :
        "Each ally has six actions. Move into range and fire.";
    fire(on_start);
    if (!event_message.empty()) message=event_message;
}
void Session::commit(CampaignMemory* memory) const {
    if(result==1&&memory)std::copy(variables.begin()+first_campaign_variable,variables.end(),memory->begin());
}
void Session::fire(int event,Cell cell,int kind) {
    if(result) return;
    for(std::size_t i=0; i<scene.rules.size() && i<fired.size(); ++i) {
        const auto& r=scene.rules[i];
        if (r.event!=event || (r.once&&fired[i])) continue;
        if(event!=on_start && event!=on_turn &&
           ((r.cell!=Cell{-1,-1} && r.cell!=cell) || (r.kind!=-1 && r.kind!=kind))) continue;
        auto& var=variables.at(r.variable);
        if ((r.compare==equal && var!=r.value) || (r.compare==not_equal && var==r.value) ||
            (r.compare==less && var>=r.value) || (r.compare==at_least && var<r.value)) continue;
        fired[i]=true;
        if(!r.text.empty()) event_message=r.text;
        switch(r.action) {
        case set_var:var=r.argument;break;
        case add_var:var=std::clamp(var+r.argument,-1000000,1000000);break;
        case win:result=1;return;
        case lose:result=-1;return;
        case remove_at:{
            const int item=at(r.target);
            if(item>=0 && !allied(type(item).role) && type(item).role!=hall) {
                scene.pieces[item].hp=0;
                census();
            }
            break;
        }
        case set_objective:goal=r.text;break;
        case add_budget:scene.budget=std::clamp(scene.budget+r.argument,0,1000000);break;
        default:break;
        }
    }
}
int Session::at(Cell c) const {
    for(int i=0;i<int(scene.pieces.size());++i) if(scene.pieces[i].hp>0 && scene.pieces[i].cell==c)return i;
    return -1;
}
std::vector<Cell> Session::path(Cell from,Cell to,bool near) const {
    if(!map.contains(to)||!map.contains(from))return {};
    auto index=[&](Cell c){return int(map.index(c));};
    std::vector<int> parent(map.terrain.size(),-1);
    for(auto& p:scene.pieces) if(p.hp>0)parent[index(p.cell)]=-2;
    parent[index(from)]=index(from);
    std::vector<Cell> queue{from};
    for(std::size_t head=0;head<queue.size();++head) {
        auto c=queue[head];
        if(dist(c,to)<=int(near)){
            std::vector<Cell> out;
            while(c!=from) {out.push_back(c);int id=parent[index(c)];c={id%map.width,id/map.width};}
            std::reverse(out.begin(),out.end());return out;
        }
        for(auto d:{Cell{1,0},Cell{0,1},Cell{-1,0},Cell{0,-1}}){
            Cell n{c.x+d.x,c.y+d.y};
            if(!map.contains(n)||parent[index(n)]!=-1||map.terrain[index(n)].tile==Tile::water||
                std::abs(map.terrain[index(n)].elevation-map.terrain[index(c)].elevation)>1)continue;
            parent[index(n)]=index(c); queue.push_back(n);
        }
    }
    return {};
}
void Session::census(){
    food=beds=income=available=0;
    int parks=0;
    for(int i=0;i<int(scene.pieces.size());++i)if(scene.pieces[i].hp>0){
        const auto& k=type(i);
        switch(k.role){
        case orchard:food+=k.strength;break;
        case home:beds+=k.strength;break;
        case garden:parks+=k.strength;break;
        case hall:income+=k.strength;break;
        case mill:income+=k.strength;break;
        case market:income+=std::min(k.strength,population*2);break;
        case foe:++available;break;
        default:break;
        }
    }
    if(scene.mode==settlement){available=std::min({beds,food,12+parks});income+=population/2;}
}
std::string Session::objective() const {
    using std::to_string;
    if(!goal.empty())return goal;
    if(scene.mode==custom)return "Explore and interact";
    if(scene.mode==settlement)return "Residents  "+to_string(population)+" / "+to_string(scene.target);
    if(scene.mode==tactics)return "Eliminate the patrol   /   "+to_string(available)+" remaining";
    return score>=scene.target ? "Reach the exit" : "Collect relics   /   "+to_string(score)+" of "+to_string(scene.target);
}
bool Session::interact(Cell c,int building,TravelTrace* trace){
    if(trace){trace->clear();trace->resize(scene.pieces.size());}
    event_message.clear();
    const bool accepted=interact_impl(c,building,trace);
    if(!event_message.empty())message=event_message;
    return accepted;
}
bool Session::interact_impl(Cell c,int building,TravelTrace* trace){
    auto refuse=[&](std::string s){message=std::move(s);return false;};
    if(result||!map.contains(c))return false;
    int i=at(c);
    auto& party=scene.pieces;
    if(scene.mode==settlement){
        if(i>=0){
            if(building==-2 && type(i).role>=home && type(i).role<=market) {
                scene.budget+=type(i).cost/2;party[i].hp=0;census();message="Site cleared. Half of the cost was recovered.";
                fire(on_clear,c,party[i].kind);return true;
            }
            message=type(i).name+"   /   "+type(i).line;
            fire(on_use,c,party[i].kind);return true;
        }
        if(building<0||building>=int(scene.kinds.size()))return refuse("Select a building first.");
        const auto& k=scene.kinds[building];
        if(k.role<home||k.role>market||map.terrain[map.index(c)].tile==Tile::water)return refuse("Choose a free land cell.");
        if(scene.budget<k.cost)return refuse("Advance a month to earn more income.");
        if(!std::ranges::any_of(party,[&](auto& p){int r=scene.kinds[p.kind].role;return p.hp>0&&r>=hall&&r<=market&&dist(p.cell,c)<=5;}))
            return refuse("Build within five cells of the town.");
        if(party.size()>=4096)return refuse("The settlement has reached its construction limit.");
        party.push_back({building,c,k.hp}); scene.budget-=k.cost;census();
        message=k.name+" built. "+k.line;
        fire(on_build,c,building);return true;
    }
    if(i>=0&&allied(type(i).role)){
        active=i;message=type(i).name+" selected.";
        fire(on_use,c,party[i].kind);return true;
    }
    auto& actor=party[active];const auto& k=type(active);
    int r=i<0 ? -1:type(i).role;
    if(r==obstacle && scene.mode!=custom && scene.rules.empty())return refuse("The route is blocked.");
    int reach=r==foe ? k.range : i>=0?1:0;
    auto steps=path(actor.cell,c,i>=0);
    if(dist(actor.cell,c)>reach&&steps.empty())return refuse("No route to that cell.");
    int moved=0;
    for(auto step:steps){
        if(dist(actor.cell,c)<=reach)break;
        if(scene.mode==tactics&&actor.spent>=6)break;
        Cell old=actor.cell;
        actor.heading=step.x>old.x ? 0:step.y>old.y ? 2:step.x<old.x ? 4:6;
        actor.cell=step;++actor.spent;++moved;
        if(trace)(*trace)[active].push_back({moved,step});
        if(scene.mode==adventure || scene.mode==custom) for(int j=0;j<int(party.size());++j)
            if(j!=active&&allied(type(j).role)&&party[j].hp>0&&dist(party[j].cell,old)<=3){
                std::swap(party[j].cell,old);
                if(trace)(*trace)[j].push_back({moved,party[j].cell});
            }
        fire(on_enter,step,actor.kind);
        if(result || (i>=0 && party[i].hp<=0))return true;
    }
    if(dist(actor.cell,c)>reach) {message="Move limit reached. Select another ally or end turn.";return moved>0;}
    if(i<0){message=k.name+" moved.";return moved>0;}
    const auto& target=type(i);
    message=target.name+"   /   "+target.line;
    if(r==foe) {
        if(scene.mode==tactics&&actor.spent>4){message="Firing needs two actions.";return moved>0;}
        actor.spent+=2;
        party[i].hp-=k.strength;
        message=k.name+" hit "+target.name+" for "+std::to_string(k.strength)+".";
        if(party[i].hp<=0){++kills;census();scene.budget+=target.cost;message=target.name+" defeated.";
            fire(on_defeat,c,party[i].kind);
        }else if((scene.mode==adventure || scene.mode==custom) && dist(actor.cell,c)<=target.range){
            actor.hp-=target.strength;
            if(actor.hp<=0) {
                fire(on_defeat,actor.cell,actor.kind);
                if(!result)result=-1;
            }
        }
    }else if(r==relic){
        ++score;party[i].hp=0;scene.budget+=target.cost;
        fire(on_collect,c,party[i].kind);
    }else if(r==spring){
        actor.hp=std::min(k.hp,actor.hp+target.strength);party[i].hp=0;
        fire(on_collect,c,party[i].kind);
    }
    fire(on_use,c,party[i].kind);
    if(result)return true;
    if(!available && scene.mode==tactics)result=1;
    if(r==exit_gate && scene.mode!=custom) {
        if(score>=scene.target)result=1;
        else return refuse("The exit is sealed until all relics are recovered.");
    }
    return true;
}
void Session::end_turn(TravelTrace* trace){
    if(trace){trace->clear();trace->resize(scene.pieces.size());}
    if(result)return;
    event_message.clear();
    end_turn_impl(trace);
    if(!event_message.empty())message=event_message;
}
void Session::end_turn_impl(TravelTrace* trace){
    if(scene.mode==adventure || scene.mode==custom) {
        if(scene.rules.empty() && scene.mode==adventure)return;
        fire(on_turn);
        if(!result && turn<1000000)++turn;
        return;
    }
    auto& items=scene.pieces;
    if(scene.mode==settlement){
        census();scene.budget=std::min(1000000,scene.budget+income);
        population=std::min(available,population+4);
        message="Monthly accounts settled. Build homes, farms and parks to attract residents.";
    } else {
        for(int i=0;i<int(items.size());++i){
            auto& unit=items[i];unit.spent=0;
            if(type(i).role!=foe||unit.hp<=0)continue;
            int target=-1, best=10000;
            for(int j=0;j<int(items.size());++j)if(items[j].hp>0&&allied(type(j).role)&&dist(unit.cell,items[j].cell)<best){
                target=j;best=dist(unit.cell,items[j].cell);
            }
            if(target<0){result=-1;return;}
            auto& prey=items[target];
            auto route=path(unit.cell,prey.cell,true);
            for(int j=0;j<std::min(4,int(route.size())) && dist(unit.cell,prey.cell)>type(i).range;++j){
                unit.cell=route[j];
                if(trace)(*trace)[i].push_back({j+1,unit.cell});
            }
            if(dist(unit.cell,prey.cell)<=type(i).range){
                prey.hp-=type(i).strength;
                if(prey.hp<=0)fire(on_defeat,prey.cell,prey.kind);
                if(result)return;
            }
        }
        if(items[active].hp<=0){
            result=-1;
            for(int i=0;i<int(items.size());++i)if(items[i].hp>0&&allied(type(i).role)){active=i;result=0;break;}
        }
        message="New turn. Each ally has six actions.";
    }
    fire(on_turn);
    if(!result && scene.mode==settlement && population>=scene.target)result=1;
    if(!result&&++turn>scene.limit)result=-1;
}
bool trial(const Project& p,std::istream& in,std::ostream& out,std::string& error,CampaignMemory* memory) {
    Session game(p,memory);
    std::string op;
    int count=0;
    while(in>>op){
        if(++count>20000){error="Too many orders.";return false;}
        if(op=="next")game.end_turn();
        else{
            int x{},y{},item=-1;
            if(op=="build")in>>item;
            else if(op!="use"){error="Expected use, build or next.";return false;}
            if(!(in>>x>>y)||!game.interact({x,y},item)){error=game.message;return false;}
        }
        out<<count<<' '<<game.turn<<' '<<game.scene.budget<<' '<<game.objective()<<' '<<game.message;
        if(!game.scene.rules.empty())for(int i=0;i<variable_count;++i)
            if(game.variables[i])out<<"  v"<<i<<'='<<game.variables[i];
        out<<'\n';
    }
    out<<"outcome="<<(game.result==1?"win":game.result==-1?"loss":"playing")<<'\n';
    if(out.good())game.commit(memory);
    return out.good();
}
}
