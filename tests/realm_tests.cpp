#include "content.hpp"
#include "game_book.hpp"
#include "realm.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
using namespace sy;
namespace fs=std::filesystem;

void require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

struct Workspace {
    fs::path root;
    Workspace() {
        const auto stamp=std::chrono::steady_clock::now().time_since_epoch().count();
        root=fs::temp_directory_path()/("Switchyard-realm-"+std::to_string(stamp));
        require(fs::create_directory(root),"Cannot create test workspace.");
    }
    ~Workspace() { std::error_code ec; fs::remove_all(root,ec); }
};

void validate_scenes() {
    std::string error;
    for (int mode : {realm::adventure,realm::settlement,realm::tactics}) {
        auto p=book::level(mode,0).project;
        require(validate(p,error),error);
        const auto& s=*p.scene;
        std::stringstream bytes;
        realm::write(bytes,s);
        realm::Scene loaded;
        std::string header;
        bytes>>header;
        require(header=="scene" && realm::read(bytes,loaded,error) && s==loaded,"Scene round trip changed authored values.");
        const auto reject = [&](auto change) {
            auto bad=p;
            change(bad,*bad.scene);
            error.clear();
            require(!validate(bad,error) && !error.empty(),"Invalid scene passed project validation.");
        };
        reject([](Project&, auto& scene) { scene.kinds[0].model=0; });
        reject([](Project&, auto& scene) { scene.kinds[0].name.clear(); });
        reject([](Project&, auto& scene) { scene.kinds[0].strength=0; });
        reject([](Project&, auto& scene) { scene.limit=0; });
        reject([](Project&, auto& scene) { scene.pieces[0].kind=500; });
        reject([](Project&, auto& scene) { scene.pieces[0].cell=scene.pieces[1].cell; });
        reject([](Project& map, auto& scene) { map.terrain[map.index(scene.pieces[0].cell)].tile=Tile::water; });
        reject([](Project& map, auto&) { map.skirmish=rts::defaults(map); });
        reject([](Project&, auto& scene) { scene.pieces.erase(scene.pieces.begin()); });
        if (mode==realm::adventure) reject([](Project&, auto& scene) { scene.target=4; });
        if (mode==realm::tactics) reject([](Project&, auto& scene) {
            std::erase_if(scene.pieces,[&](const auto& piece) { return scene.kinds[piece.kind].role==realm::foe; });
        });
    }
    for (const char* malformed : {"2 1 3 0 1 1 1","1 2 3 0 20 999 1","1 1 3 0 3 1 1 \"short\""}) {
        realm::Scene draft;
        std::istringstream input(malformed);
        require(!realm::read(input,draft,error),"Malformed scene parsed.");
    }
}

void adventure() {
    auto p=book::level(realm::adventure,0).project;
    realm::Session game(p);
    require(!game.interact({14,14}),"Scenery was traversable.");
    require(!game.interact({38,18}) && game.result==0,"Reached the exit without relics.");
    require(game.interact({16,17}) && game.message.find("east road")!=std::string::npos,"Resident dialogue missing.");
    const auto scout=game.scene.pieces[1].cell;
    require(game.interact({17,12}) && game.at({17,12})<0 && game.score==1 && game.scene.budget==35,
            "The collected relic was not consumed.");
    require(game.scene.pieces[1].cell!=scout,"Companion did not follow the leader.");
    require(game.interact({17,12}) && game.score==1,"A collected item counted twice.");
    const auto route=game.path(game.scene.pieces[game.active].cell,{38,18},true);
    require(!route.empty() && std::ranges::all_of(route,[&](Cell c) {
        return p.terrain[p.index(c)].tile!=Tile::water && game.at(c)<0;
    }),"Route used an obstacle or water.");
    for (int y=0; y<p.height; ++y) p.terrain[p.index({27,y})].tile=Tile::water;
    require(game.path({17,12},{38,18},true).empty(),"Route crossed a sealed river.");

    auto fight=book::level(realm::adventure,0).project;
    fight.scene->kinds[0].range=1;
    realm::Session battle(fight);
    require(battle.interact({23,19}) && battle.scene.pieces[0].hp==149,"Enemy failed to retaliate.");
    require(battle.interact({23,19}) && battle.kills==1,"Defeated enemy remained active.");
    require(battle.interact({17,21}) && battle.scene.pieces[0].hp==170 && battle.at({17,21})<0,
            "Healing spring did not restore and expire.");
}

void settlement() {
    const auto p=book::level(realm::settlement,0).project;
    realm::Session town(p);
    require(town.available==8 && town.food==12 && town.income==48,"Initial census incorrect.");
    require(!town.interact({43,32},1) && town.scene.budget==520,"Built outside town.");
    require(town.interact({16,16},1) && town.beds==16 && town.available==12 && town.scene.budget==465,
            "Beds exceeded food capacity or construction cost was wrong.");
    require(town.interact({16,16},-2) && town.beds==8 && town.scene.budget==492,"Half-cost recovery failed.");
    town.end_turn();
    require(town.turn==2 && town.population==4 && town.scene.budget==540,"Monthly income or growth incorrect.");
    town.scene.budget=0;
    require(!town.interact({16,16},2),"Unfunded building accepted.");
    while (!town.result) town.end_turn();
    require(town.result==-1 && !town.interact({16,16},1),"Expired charter remained playable.");
}

void tactics() {
    auto p=book::level(realm::tactics,2).project;
    realm::Session battle(p);
    require(battle.interact({20,18}) && battle.scene.pieces[0].spent==3,"Advance and firing did not charge actions.");
    require(battle.interact({20,18}) && battle.scene.pieces[0].spent==5,"Second attack cost changed.");
    require(!battle.interact({20,18}) && battle.kills==0,"Fired with one action remaining.");
    require(battle.interact({15,20}) && battle.active==1,"Could not switch allies.");
    battle.end_turn();
    require(battle.turn==2 && battle.scene.pieces[0].spent==0 && battle.scene.pieces[0].hp<170,
            "Enemy turn did not attack or reset actions.");
    p.scene->limit=1;
    realm::Session timed(p);
    timed.end_turn();
    require(timed.result==-1,"Unfinished tactics mission exceeded its turn limit.");
}

std::string run(const Campaign& campaign, const fs::path& root, const std::string& text, bool expect=true) {
    std::istringstream orders(text);
    std::ostringstream out;
    std::string error;
    bool success=book::play_book(campaign,root,orders,out,error);
    if (expect) require(success,campaign.title+" failed. "+error);
    else require(!success && !error.empty(),"Malformed campaign script was accepted.");
    return out.str();
}

void sharing(Campaign& campaign, const fs::path& manifest, bool rts_level) {
    std::string error;
    const auto root=manifest.parent_path();
    CampaignProject first;
    require(load_campaign_project(campaign,root,"chapter1",first,error),error);
    auto& p=first.project;
    if (rts_level) p.skirmish->types[0].name="Shared headquarters";
    else p.scene->kinds[0].name="Shared leader";
    require(save_project(p,first.file,error),error);
    require(book::share(campaign,manifest,p,error),error);
    Campaign reloaded;
    require(load_campaign(manifest,reloaded,error) && reloaded==campaign,"Shared roster manifest changed on disk.");
    for (const auto& m : reloaded.missions) {
        CampaignProject assets;
        require(load_campaign_project(reloaded,root,m.id,assets,error),error);
        const auto& chapter=assets.project;
        if (rts_level) require(chapter.skirmish->types==p.skirmish->types,"Shared RTS type was lost.");
        else require(chapter.scene->kinds==p.scene->kinds,"Shared party type was lost.");
        require(chapter.title==m.title,"Sharing changed the chapter title.");
    }
    auto before=campaign;
    require(!book::append(campaign,manifest,99,error) && campaign==before,"Invalid append modified the campaign.");
    require(book::append(campaign,manifest,realm::settlement,error),error);
    require(campaign.missions.size()==before.missions.size()+1 &&
            campaign.missions[before.missions.size()-1].on_win==campaign.missions.back().id,
            "Appending a chapter did not wire its predecessor.");
    require(validate_campaign_files(campaign,root,error),error);
}

void campaigns(const fs::path& proofs) {
    Workspace temp;
    std::string error;
    require(!book::create(temp.root/"invalid",7,"Wrong",error),"Unknown template accepted.");
    {
        const auto folder=temp.root/"Blank";
        require(!book::create(folder,6,"Test",error,6,257),"Invalid dimensions accepted.");
        require(book::create(folder,6,"Test",error,136,83),error);
        const auto manifest=folder/"game.sycampaign";
        Campaign game;
        require(load_campaign(manifest,game,error),error);
        require(book::append(game,manifest,5,error,6,6),error);
        const auto orders="level chapter1\nuse 70 41\nfinish\nlevel "+game.missions[1].id+"\nuse 5 3\nfinish\n";
        require(run(game,folder,orders).ends_with("campaign=victory\n"),"Blank game could not finish.");
    }
    constexpr std::array<std::size_t,6> counts{4,3,3,3,5,3};
    for (int mode=0; mode<6; ++mode) {
        const auto root=temp.root/std::to_string(mode);
        const auto manifest=root/"game.sycampaign";
        require(book::create(root,mode,book::titles[mode],error),error);
        require(!book::create(root,mode,"Overwrite",error),"Creation overwrote an existing game.");
        Campaign c;
        require(load_campaign(manifest,c,error),error);
        require(c.missions.size()==counts[mode] && c.title==book::titles[mode],"Wrong template or chapter count.");
        require(validate_campaign_files(c,root,error),error);
        std::ifstream in(proofs/(std::to_string(mode)+".orders"));
        require(in.good(),"Missing proof orders in "+proofs.string());
        std::string text{std::istreambuf_iterator<char>(in),{}};
        const auto trace=run(c,root,text);
        require(trace.ends_with("campaign=victory\n"),"Campaign did not end in victory.");
        require(trace==run(c,root,text),"Campaign replay trace changed.");
        std::size_t cursor=0;
        for (const auto& chapter : c.missions) {
            const auto title=trace.find(chapter.id+"  "+chapter.title+"\n",cursor);
            const auto won=trace.find("outcome=win",title);
            require(title!=trace.npos && won!=trace.npos,"Skipped or lost chapter.");
            cursor=won+11;
        }
        run(c,root,"level chapter2\nfinish\n",false);
        run(c,root,"level chapter1\n",false);
        run(c,root,"level chapter1\nbad-order\nfinish\n",false);
        if(mode==5){
            require(trace.find("Your guild token is worth 50 coins")!=trace.npos,"Optional keeper choice was forgotten.");
            auto skip=text;skip.erase(skip.find("use 14 17"),std::string("use 14 17").size());
            auto alternative=run(c,root,skip);
            require(alternative.find("Your guild token is worth 50 coins")==alternative.npos &&
                alternative.ends_with("campaign=victory\n"),"A skipped choice leaked across campaigns.");
            auto progress=start_campaign(c);
            progress.memory.front()=1;progress.memory.back()=-42;
            auto checkpoint=root/"test.syprogress";
            require(save_campaign_progress(checkpoint,c,progress,error),error);
            CampaignProgress loaded;
            require(load_campaign_progress(checkpoint,c,loaded,error) && loaded==progress,"Checkpoint forgot campaign variables.");
            progress.memory[1]=1000001;
            require(!save_campaign_progress(checkpoint,c,progress,error),"Invalid campaign value accepted.");
            std::ofstream(checkpoint)<<"SYPROGRESS 1 "<<c.id<<" chapter1 0 0 0\n";
            require(load_campaign_progress(checkpoint,c,loaded,error)&&loaded==start_campaign(c),"Legacy checkpoint failed.");
            std::ofstream(checkpoint)<<"SYPROGRESS 2 "<<c.id<<" chapter1 0 0 0 1 2 3\n";
            require(!load_campaign_progress(checkpoint,c,loaded,error),"Truncated campaign values accepted.");
            auto level=book::level(realm::custom,0);
            realm::CampaignMemory memory{};memory.front()=69;
            realm::Session attempt(level.project,&memory);
            require(attempt.variables[16]==69&&attempt.variables[0]==0,"Campaign variable scope.");
            attempt.variables[16]=72;attempt.result=-1;attempt.commit(&memory);
            require(memory.front()==69,"Lost chapter committed changes.");
        }
        if (mode==1) {
            run(c,root,"level chapter1\nuse 17 12\nfinish\n",false);
            run(c,root,text+"\nlevel chapter1\n",false);
        }
        if (mode==2) {
            auto loss=c;
            loss.missions.front().on_loss.clear();
            std::string orders="level chapter1\n";
            for (int i=0; i<18; ++i) orders+="next\n";
            orders+="finish\n";
            require(run(loss,root,orders).ends_with("campaign=defeat\n"),"Failure branch did not end the game.");
            require(run(c,root,orders+text).ends_with("campaign=victory\n"),"Retry failed to reset chapter.");
        }
        if (mode==0 || mode==1) sharing(c,manifest,mode==0);
        std::cout<<book::titles[mode]<<" passed "<<counts[mode]<<" chapters.\n";
    }
}
} // namespace

int main(int argc, char** argv) try {
    validate_scenes();
    adventure();
    settlement();
    tactics();
    const auto proof=argc>1 ? fs::path(argv[1]) : fs::path(__FILE__).parent_path().parent_path()/"proof";
    campaigns(proof);
    return 0;
} catch (const std::exception& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
}
