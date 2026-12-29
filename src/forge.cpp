#include "content.hpp"
#include "campaign_flow.hpp"
#include "landscape.hpp"
#include "starter.hpp"
#include <switchyard/forge.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstring>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string_view>

namespace {
using namespace sy;
namespace fs=std::filesystem;

void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

std::string text(const char* s, std::size_t limit=128) {
    if (!s) return {};
    const auto count=strnlen_s(s,limit+1);
    check(count<=limit,"A plugin string is too long.");
    return {s,count};
}

// Data in the catalog is borrowed. Everything copied into Draft is owned
// by the host, so the authoring DLL can unload before validation and saving.
struct Chapter { Project map; std::string briefing; };
struct Draft {
    std::string title, error;
    std::vector<Chapter> levels;
    Project& current() {
        check(!levels.empty(),"Begin a level before adding content.");
        return levels.back().map;
    }
    rts::Definition& battle() {
        check(current().skirmish.has_value(),"RTS operation in a scene level.");
        return *current().skirmish;
    }
    realm::Scene& scene() {
        check(current().scene.has_value(),"Scene operation in an RTS level.");
        return *current().scene;
    }
};

// Never unwind a host exception through a third-party callback.
template<class F>
SY_ForgeResult call(void* context,F fn) noexcept {
    if (!context) return 0;
    auto& d=*static_cast<Draft*>(context);
    if (!d.error.empty()) return 0;
    try { fn(d); return 1; }
    catch (const std::exception& e) {
        try { d.error=e.what(); } catch (...) {}
    } catch (...) {
        try { d.error="Unexpected error while authoring the template."; } catch (...) {}
    }
    return 0;
}

SY_ForgeResult SY_FORGE_CALL level(void* c,int mode,const char* title,const char* briefing,int w,int h) {
    return call(c,[&](Draft& d) {
        check(d.levels.size()<64,"A game can have at most 64 levels.");
        check(mode>=SYF_RTS && mode<=SYF_CUSTOM,"Unknown game mode.");
        check(w>0 && w<=max_map_size && h>0 && h<=max_map_size,"Level dimensions must be 1 to 256.");
        auto& item=d.levels.emplace_back();
        item.briefing=text(briefing,4096);
        auto& p=item.map;
        p.title=text(title);
        p.objective=ObjectiveMode::elimination;
        p.width=w; p.height=h;
        p.terrain.resize(w*h);
        if (mode==SYF_RTS) p.skirmish.emplace();
        else p.scene.emplace().mode=mode;
    });
}
SY_ForgeResult SY_FORGE_CALL paint(void* c,int x,int y,int w,int h,int surface,int elevation) {
    return call(c,[&](Draft& d) {
        auto& p=d.current();
        check(p.contains({x,y}) && w>0 && h>0 && w<=p.width-x && h<=p.height-y,"Paint rectangle exceeds the map.");
        check(surface>=0 && surface<=land::surface_count && elevation>=0 && elevation<=7,"Invalid surface or elevation.");
        const Terrain tile{land::surface_tile(surface),std::uint8_t(elevation),false,std::uint16_t(surface)};
        for (int row=y; row<y+h; ++row)
            std::fill_n(p.terrain.begin()+p.index({x,row}),w,tile);
    });
}
SY_ForgeResult SY_FORGE_CALL faction(void* c,int side,const char* name,int credits) {
    return call(c,[&](Draft& d) {
        check(side==0 || side==1,"Faction index must be 0 or 1.");
        d.battle().factions[side]={text(name),credits};
    });
}
SY_ForgeResult SY_FORGE_CALL strategy(void* c,int fog,int radius,int group) {
    return call(c,[&](Draft& d) {
        auto& rules=d.battle();
        check(fog==0 || fog==1,"Fog is either 0 or 1.");
        rules.fog=fog!=0; rules.build_radius=radius; rules.attack_group=group;
    });
}
SY_ForgeResult SY_FORGE_CALL add_type(void* c,const SY_ForgeTypeV1* t) {
    return call(c,[&](Draft& d) {
        check(t && t->struct_size==sizeof(*t),"Expected an RTS type v1.");
        auto& roster=d.battle().types;
        check(roster.size()<rts::max_types,"Too many RTS types.");
        roster.push_back({t->id,text(t->name),rts::Role(t->role),t->cost,t->ticks,t->hp,t->speed,t->range,
                          t->damage,t->cooldown,t->power,t->faction,t->producer,t->prerequisite,t->model,t->behavior});
    });
}
SY_ForgeResult SY_FORGE_CALL deploy(void* c,int side,unsigned type,int x,int y) {
    return call(c,[&](Draft& d) {
        auto& units=d.battle().starts;
        check(units.size()<rts::max_starts,"Too many initial RTS units.");
        units.push_back({side,type,{x,y}});
    });
}
SY_ForgeResult SY_FORGE_CALL ore(void* c,int x,int y,int amount) {
    return call(c,[&](Draft& d) {
        auto& deposits=d.battle().deposits;
        check(deposits.size()<rts::max_deposits,"Too many ore deposits.");
        deposits.push_back({{x,y},amount});
    });
}
SY_ForgeResult SY_FORGE_CALL goal(void* c,int kind,int x,int y,int radius,int amount,int deadline,unsigned type) {
    return call(c,[&](Draft& d) { d.battle().goal={kind,{x,y},radius,amount,deadline,type}; });
}
SY_ForgeResult SY_FORGE_CALL scene(void* c,int target,int budget,int limit) {
    return call(c,[&](Draft& d) {
        auto& level_scene=d.scene();
        level_scene.target=target; level_scene.budget=budget; level_scene.limit=limit;
    });
}
SY_ForgeResult SY_FORGE_CALL add_kind(void* c,const SY_ForgeKindV1* k) {
    return call(c,[&](Draft& d) {
        check(k && k->struct_size==sizeof(*k),"Expected a scene kind v1.");
        auto& kinds=d.scene().kinds;
        check(kinds.size()<256,"Too many scene kinds.");
        kinds.push_back({text(k->name),k->role,k->model,k->hp,k->strength,k->cost,k->range,text(k->dialogue)});
    });
}
SY_ForgeResult SY_FORGE_CALL place(void* c,int kind,int x,int y,int heading) {
    return call(c,[&](Draft& d) {
        auto& pieces=d.scene().pieces;
        check(pieces.size()<4096,"Too many scene objects.");
        pieces.push_back({kind,{x,y},0,heading});
    });
}
SY_ForgeResult SY_FORGE_CALL story_goal(void* c,const char* objective) {
    return call(c,[&](Draft& d) { d.scene().goal=text(objective); });
}
SY_ForgeResult SY_FORGE_CALL story_rule(void* c,const SY_ForgeRuleV1* r) {
    return call(c,[&](Draft& d) {
        check(r && r->struct_size==sizeof(*r),"Expected a scene rule v1.");
        check(r->once==0 || r->once==1,"Set the once flag to 0 or 1.");
        auto& rules=d.scene().rules;
        check(rules.size()<realm::max_rules,"Too many story rules.");
        rules.push_back({r->event,{r->x,r->y},r->kind,r->variable,r->compare,r->value,r->action,
                         r->argument,{r->target_x,r->target_y},r->once!=0,text(r->text)});
    });
}

struct Library {
    HMODULE module{};
    ~Library() { if (module) FreeLibrary(module); }
};

Draft load(const fs::path& plugin,std::wstring_view selected,bool listing) {
    check(fs::is_regular_file(plugin) && _wcsicmp(plugin.extension().c_str(),L".dll")==0,"Supply one explicit trusted DLL path.");
    Library library{LoadLibraryExW(plugin.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32)};
    check(library.module!=nullptr,"Windows could not load that DLL. Check the architecture and dependencies.");
    const auto proc=GetProcAddress(library.module,SY_FORGE_ENTRY);
    check(proc!=nullptr,"Expected a Forge authoring plugin exporting sy_forge_query.");
    auto query=std::bit_cast<SY_ForgeQueryV1>(proc);
    SY_ForgeCatalogV1 catalog{sizeof(SY_ForgeCatalogV1)};
    check(query(SY_FORGE_ABI_V1,&catalog)==1 && catalog.struct_size==sizeof(catalog) &&
          catalog.abi_version==SY_FORGE_ABI_V1 && catalog.count && catalog.count<=64 && catalog.templates,
          "Expected an ABI v1 catalog with 1 to 64 templates.");
    const SY_ForgeTemplateV1* pick=nullptr;
    std::set<std::string> ids;
    for (unsigned i=0; i<catalog.count; ++i) {
        const auto& entry=catalog.templates[i];
        check(entry.struct_size==sizeof(entry) && entry.build,"Invalid v1 template record.");
        auto id=text(entry.id,64), title=text(entry.title);
        check(!id.empty() && std::ranges::all_of(id,[](char ch) {
            return (ch>='a' && ch<='z') || (ch>='0' && ch<='9') || ch=='-' || ch=='_';
        }) && ids.insert(id).second,"Use unique lowercase ASCII template IDs with digits, hyphens or underscores.");
        check(valid_project_title(title),"Template title needs printable UTF-8.");
        if (listing) std::cout<<id<<'\t'<<title<<'\n';
        else if (std::wstring(id.begin(),id.end())==selected) pick=&entry;
    }
    Draft d;
    if (listing) return d;
    check(pick!=nullptr,"Unknown template ID. Run syforge list on the plugin.");
    d.title=text(pick->title);
    const SY_ForgeHostV1 host{sizeof(SY_ForgeHostV1),SY_FORGE_ABI_V1,&d,level,paint,faction,strategy,add_type,
                               deploy,ore,goal,scene,add_kind,place,story_goal,story_rule};
    const auto ok=pick->build(&host);
    check(d.error.empty(),"Chapter "+std::to_string(d.levels.size())+" failed. "+d.error);
    check(ok==1 && !d.levels.empty(),"The plugin did not finish authoring a game.");
    return d;
}

struct Stage {
    fs::path path;
    ~Stage() {
        if (path.empty()) return;
        std::error_code ec;
        fs::remove_all(path,ec);
    }
};

void publish(const Draft& draft,const fs::path& folder) {
    const auto stamp=std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    Campaign c;
    c.title=draft.title; c.id="forge-"+stamp; c.entry="chapter1"; c.menu="title.symenu";
    std::string why;
    for (std::size_t i=0; i<draft.levels.size(); ++i) {
        const auto& item=draft.levels[i];
        const auto id="chapter"+std::to_string(i+1);
        if (!validate(item.map,why)) throw std::runtime_error(id+" failed validation. "+why);
        CampaignMission m;
        m.id=id; m.title=item.map.title; m.project=id+".syd"; m.briefing=item.briefing;
        m.on_loss=id;
        if (i+1<draft.levels.size()) m.on_win="chapter"+std::to_string(i+2);
        c.missions.push_back(std::move(m));
    }
    check(validate_campaign(c,why),why);
    fs::create_directories(folder.parent_path());
    const auto temporary=folder.parent_path()/("syforge-stage-"+stamp);
    check(fs::create_directory(temporary),"Cannot reserve a staging folder.");
    Stage stage{temporary};
    for (std::size_t i=0; i<c.missions.size(); ++i) {
        const auto& p=draft.levels[i].map;
        auto path=stage.path/c.missions[i].project;
        check(save_project(p,path,why),why);
        check(save_look(path.replace_extension(".sylook"),default_project_look(p),why),why);
    }
    auto menu=default_menu(c.title);
    auto& items=menu.screens.front().items;
    items[1].text=c.missions.front().title;
    items[2].text="New game";
    items[3]=items[4]; items[3].x=496; items[3].y=206;
    items[4]=items.back(); items[4].x=60; items[4].y=300;
    items.resize(5);
    check(save_menu(stage.path/c.menu,menu,why),why);
    check(validate_campaign_files(c,stage.path,why),why);
    check(save_campaign(c,stage.path/"game.sycampaign",why),why);
    check(MoveFileW(stage.path.c_str(),folder.c_str())!=FALSE,"Cannot publish the game. Choose an unused folder.");
    stage.path.clear();
    std::cout<<c.title<<"  "<<c.missions.size()<<" chapters\n";
    std::wcout<<(folder/"game.sycampaign").wstring()<<L'\n';
}
} // namespace

int wmain(int argc,wchar_t** argv) try {
    const bool list=argc==3 && std::wstring_view(argv[1])==L"list";
    const bool bake=argc==5 && std::wstring_view(argv[1])==L"bake";
    if (!list && !bake) {
        std::cerr<<"syforge list <trusted.dll>\nsyforge bake <trusted.dll> <template-id> <new-folder>\n"
                    "Both commands execute native code. Use only trusted libraries.\n";
        return 2;
    }
    const auto dll=fs::absolute(argv[2]);
    if (list) load(dll,{},true);
    else {
        auto folder=fs::absolute(argv[4]).lexically_normal();
        if (!folder.has_filename()) folder=folder.parent_path();
        check(!fs::exists(folder),"Destination already exists. Choose a new folder.");
        const auto draft=load(dll,argv[3],false);
        publish(draft,folder);
    }
    return 0;
} catch (const std::exception& ex) {
    std::cerr<<"syforge failed. "<<ex.what()<<'\n';
    return 1;
} catch (...) {
    std::cerr<<"syforge failed inside the native authoring plugin.\n";
    return 1;
}
