// Drive the same panel code as Studio without creating a window or sending
// operating-system input. A new prompt in a tested action must fail the test.
#include "../src/studio_win.hpp"
#include <commdlg.h>
#include <chrono>
#include <iostream>
#include <stdexcept>

namespace {
bool attempted_dialog{};
template<class Result,class... Args> Result refuse_dialog(Args&&...) {
    attempted_dialog=true;
    return Result{};
}
}
#define MessageBoxW(...) refuse_dialog<int>(__VA_ARGS__)
#define DialogBoxIndirectParamW(...) refuse_dialog<INT_PTR>(__VA_ARGS__)
#define GetOpenFileNameW(...) refuse_dialog<BOOL>(__VA_ARGS__)
#define GetSaveFileNameW(...) refuse_dialog<BOOL>(__VA_ARGS__)
#define CreateWindowExW(...) refuse_dialog<HWND>(__VA_ARGS__)
#include "../src/studio_win.cpp"
#undef CreateWindowExW
#undef GetSaveFileNameW
#undef GetOpenFileNameW
#undef DialogBoxIndirectParamW
#undef MessageBoxW

namespace {
using namespace sy;
namespace fs=std::filesystem;
void check(bool passed,const std::string& reason) {
    if(!passed) throw std::runtime_error(reason);
}

struct Folder {
    fs::path root=fs::temp_directory_path()/("Switchyard-flow-"+std::to_string(GetCurrentProcessId())+
        "-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::path game=root/"Beacon";
    Folder() { check(fs::create_directory(root),"Could not reserve an isolated test folder"); }
    ~Folder() {
        std::error_code ec;
        for(const char* file:{"chapter1.syd","chapter2.syd","chapter3.syd","chapter1.sylook",
                              "chapter2.sylook","chapter3.sylook","title.symenu","game.sycampaign","edited.syd"})
            fs::remove(game/file,ec);
        fs::remove(game,ec);
        fs::remove(root,ec);
    }
};

struct Canvas {
    RECT bounds{0,0,1440,900};
    HDC dc=CreateCompatibleDC(nullptr);
    HBITMAP bitmap{};
    HGDIOBJ previous{};
    Canvas() {
        BITMAPINFO info{};
        auto& header=info.bmiHeader;
        header.biSize=sizeof(header);
        header.biWidth=bounds.right;
        header.biHeight=-bounds.bottom;
        header.biPlanes=1;
        header.biBitCount=32;
        void* pixels{};
        bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&pixels,nullptr,0);
        check(dc && bitmap && pixels,"Could not reserve the offscreen canvas");
        previous=SelectObject(dc,bitmap);
    }
    ~Canvas() {
        SelectObject(dc,previous);
        DeleteObject(bitmap);
        DeleteDC(dc);
    }
    void paint(studio::Panel& panel) {
        check(!panel.hwnd && !panel.done,"Expected an active in-memory panel");
        panel.draw(dc,bounds);
    }
    void press(studio::Panel& panel,int id) {
        paint(panel);
        const auto hit=std::ranges::find(panel.hits,id,&studio::Panel::Hit::id);
        check(hit!=panel.hits.end(),"Missing control "+std::to_string(id));
        const auto r=hit->rc;
        const POINT point{(r.left+r.right)/2,(r.top+r.bottom)/2};
        const auto front=std::ranges::find_if(panel.hits,[&](const auto& h){return PtInRect(&h.rc,point);});
        check(PtInRect(&bounds,point) && front==hit,"Control is clipped or obscured");
        panel.mouse=point;
        panel.click(front->id);
        check(!attempted_dialog,"A Studio control attempted to open a window");
    }
    void cell(studio::Panel& panel,WorldView& view,const Project& map,const Camera& camera,
              const RECT& area,Cell c,bool erase=false) {
        paint(panel);
        const POINT pt=view.cell_center(area,map,camera,c);
        check(PtInRect(&area,pt) && view.pick(area,map,camera,pt)==c,"Map projection did not round-trip");
        check(std::ranges::none_of(panel.hits,[&](const auto& h){return PtInRect(&h.rc,pt);}),
              "Control covers map target");
        panel.mouse=pt;
        panel.pointer(pt,erase);
    }
    void cell(studio::Level& panel,Cell c,bool erase=false) {
        cell(panel,panel.view,panel.p,panel.camera,panel.board,c,erase);
    }
};

void edit(Canvas& canvas,Project& map,const SceneLook& look) {
    const auto original=*map.scene;
    studio::Level editor(map,look,true);
    studio::Story rules(map,look,editor.game.scene);
    auto removal=std::ranges::find(original.rules,realm::remove_at,&realm::Rule::action);
    check(removal!=original.rules.end(),"Missing Beacon gate rule");
    const int index=int(removal-original.rules.begin());
    canvas.press(rules,100+index);
    canvas.press(rules,5); // Duplicate immediately after the selected rule.
    check(rules.selected==index+1 && rules.count()==int(original.rules.size())+1 &&
          rules.draft.rules.at(index+1)==*removal,"Rule duplicate lost data");
    canvas.press(rules,12); // Fit the full map before picking.
    canvas.press(rules,10);
    canvas.cell(rules,rules.view,map,rules.cam,rules.area,{21,17});
    check(!rules.pick && rules.draft.rules.at(index+1).cell==Cell{21,17},"Event cell was not bound");
    canvas.press(rules,11);
    canvas.cell(rules,rules.view,map,rules.cam,rules.area,{8,17});
    auto edited=*removal;
    edited.cell={21,17};
    edited.target={8,17};
    check(!rules.pick && rules.draft.rules.at(index+1)==edited,"Removal target changed the wrong fields");
    canvas.press(rules,6);
    check(rules.selected==index && rules.draft.rules.at(index)==edited &&
          rules.draft.rules.at(index+1)==*removal,"Earlier did not swap the selected rule");
    canvas.press(rules,7);
    check(rules.selected==index+1 && rules.draft.rules.at(index)==*removal &&
          rules.draft.rules.at(index+1)==edited,"Later did not restore rule order");
    canvas.press(rules,1);
    check(rules.done && editor.game.scene==original,"The rule draft leaked before application");
    // Mirror the transfer from the modal Story panel without opening its window.
    editor.remember();
    editor.game.scene=rules.draft;
    canvas.press(editor,106); // Boat shed
    canvas.press(editor,15);  // Rotate
    canvas.press(editor,5);
    constexpr Cell site{13,20};
    canvas.cell(editor,site);
    const auto placed=editor.game.scene;
    check(placed.pieces.size()==original.pieces.size()+1 &&
          placed.pieces.back()==realm::Piece{6,site,0,1},"Rotated placement failed");
    canvas.cell(editor,site,true);
    check(editor.game.scene.pieces==original.pieces,"Erase removed the wrong piece");
    canvas.press(editor,14);
    check(editor.game.scene==placed && *map.scene==original,"Undo or draft isolation failed");
    canvas.press(editor,1);
    check(editor.done && *map.scene==placed,"Level Apply did not retain the edited scene");
}

void play(Canvas& canvas,Project& map,const SceneLook& look) {
    studio::Level player(map,look,false);
    canvas.press(player,1000);
    check(player.game.type(player.game.active).role==realm::leader,"Hero selection failed");
    canvas.press(player,5);
    canvas.cell(player,{14,17});
    check(!player.game.result && player.game.at({25,18})>=0,"The sluice opened before the key");
    canvas.cell(player,{16,12});
    check(player.game.variables[0]==1 && player.game.at({16,12})<0,"Key interaction failed");
    canvas.cell(player,{21,17});
    check(player.game.at({25,18})<0 && player.game.at({8,17})<0 && !player.game.result,
          "Original or edited removal action failed");
    canvas.cell(player,{33,18});
    check(player.game.result==1,"The lighthouse did not complete the chapter");
    canvas.press(player,1);
    check(player.done,"Chapter Continue was not routed");
}
void verify_travel(Canvas& canvas){
    auto source=book::level(realm::adventure,0);
    studio::Level panel(source.project,source.look,false);
    canvas.paint(panel);
    auto& game=panel.game;
    const auto start=game.scene.pieces.at(0).cell;
    const Cell item{17,12};
    const auto path=game.path(start,item,true);
    panel.mouse=panel.view.cell_center(panel.board,source.project,panel.camera,item);
    canvas.paint(panel);
    check(panel.hint.route==path && path.size()>2,"Hover path and party route differ");
    panel.act({item},true);
    auto& motion=panel.playback;
    check(motion.before&&motion.routes.size()>1&&motion.routes.at(0).size()==path.size()&&
        !motion.routes.at(1).empty(),"Party trace missing steps");
    check(game.score==1&&panel.displayed().score==0&&panel.displayed().at(item)>=0,
          "The destination effect was shown before arrival");
    for(int i=0;i<int(path.size());++i){
        check(path.at(i)==motion.routes.at(0).at(i).cell,"Presentation cut a path corner");
        const auto elapsed=std::chrono::duration<double>(motion.seconds*(i+.5)/motion.length);
        check(motion.advance(motion.started+std::chrono::duration_cast<studio::Playback::Clock::duration>(elapsed)),
              "Travel finished early");
        const auto pose=motion.pose(0,panel.displayed().scene.pieces.at(0));
        check(pose.from==(i?path.at(i-1):start)&&pose.to==path.at(i)&&std::abs(pose.t-.5)<.001,
              "The renderer skipped an intermediate cell");
    }
    canvas.paint(panel);
    panel.act({{16,17}},true);
    check(panel.queued.has_value(),"Second order was dropped");
    panel.key(VK_RETURN);
    check(!panel.queued&&panel.displayed().score==1,"Queued command did not start at arrival");
    panel.finish_animation();
    check(!motion.before && game.message.find("east road")!=std::string::npos,"Queued interaction did not finish");
    auto tactical=book::level(realm::tactics,1);
    studio::Level turn(tactical.project,tactical.look,false);
    canvas.paint(turn);
    turn.act({{},-1,true},true);
    check(turn.playback.before&&turn.displayed().turn==1&&turn.game.turn==2,"Enemy movement skipped");
    for(size_t i=0;i<turn.playback.routes.size();++i){
        const auto& steps=turn.playback.routes[i];
        if(!steps.empty())check(steps.back().cell==turn.game.scene.pieces[i].cell,"Enemy destination mismatch");
    }
    turn.key(VK_RETURN);
    check(!turn.playback.before&&turn.displayed().turn==2,"Enemy turn did not settle");
}
void layouts(Canvas& canvas){
    const auto initial=canvas.bounds;
    for(auto bounds:{RECT{0,0,960,620},RECT{0,0,1264,641},RECT{0,0,1280,720},initial}){
        canvas.bounds=bounds;
        for(auto mode:{realm::settlement,realm::tactics,realm::custom}){
            auto source=book::level(mode,0);
            for(bool edit:{false,true}){
                studio::Level panel(source.project,source.look,edit);
                canvas.paint(panel);
                int party=0;
                for(size_t i=0;i<panel.hits.size();++i){
                    const auto& hit=panel.hits[i];
                    if(hit.id>=1000&&hit.id<6000)++party;
                    auto r=hit.rc;
                    check(r.left>=0&&r.top>=0&&r.right<=bounds.right&&r.bottom<=bounds.bottom-70,
                        "Control outside the client or in the footer");
                    for(size_t j=0;j<i;++j){
                        RECT overlap{};
                        check(!IntersectRect(&overlap,&r,&panel.hits[j].rc),"Overlapping card or button");
                    }
                }
                if(!edit&&mode==realm::tactics){
                    check(party==3,"An ally was inaccessible at small window size");
                    panel.key(VK_TAB);check(panel.game.active==1,"Tab did not select the next party member");
                    panel.key('1');check(panel.game.active==0,"Portrait shortcut failed");
                    auto contact=std::ranges::find_if(panel.hits,[](const auto& h){return h.id>=6000;});
                    if(contact!=panel.hits.end()){
                        const auto start=panel.game.scene;
                        canvas.press(panel,contact->id);
                        check(panel.game.scene==start,"Locating an enemy issued a game order");
                    }
                }
                if(!edit){
                    canvas.press(panel,1);
                    check(panel.exiting&&!panel.done,"Leave bypassed confirmation");
                    canvas.press(panel,17);
                    check(!panel.exiting&&!panel.done,"Resume did not return to play");
                }
            }
        }
    }
}
}

int main() try {
    Folder files;
    Canvas canvas;
    Campaign campaign;
    fs::path path;
    studio::Hub templates(campaign,path);
    canvas.press(templates,105);
    canvas.paint(templates);
    check(templates.templ==5 && templates.asset.project.scene &&
          templates.asset.project.scene->mode==realm::custom,"Custom project preview failed");
    std::string error;
    check(book::create(files.game,templates.templ,book::titles[5],error),error);
    path=files.game/"game.sycampaign";
    check(load_campaign(path,campaign,error),error);
    studio::Hub hub(campaign,path);
    hub.refresh();
    canvas.press(hub,102);
    check(hub.preview && hub.level==2 && hub.asset.project.title==campaign.missions.at(2).title,
          "Hub did not preview the selected chapter");
    canvas.press(hub,100);
    check(hub.preview && hub.level==0 && hub.asset.project.scene &&
          hub.asset.project.title=="Low Tide","The Beacon entry was not selected");
    canvas.press(hub,12);
    check(hub.done && hub.result==hub.asset.file,"Edit level returned the wrong project");
    edit(canvas,hub.asset.project,hub.asset.look);
    const auto edited=files.game/"edited.syd";
    check(save_project(hub.asset.project,edited,error),error);
    Project reloaded;
    check(load_project(edited,reloaded,error),error);
    check(reloaded.scene==hub.asset.project.scene,"Edited chapter lost data after reload");
    play(canvas,reloaded,hub.asset.look);
    verify_travel(canvas);
    layouts(canvas);
    check(!attempted_dialog,"A Studio action attempted to open a window");
    std::cout<<"Studio offscreen flow passed. Beacon chapter 1 completed after editing and reloading.\n";
    return 0;
} catch(const std::exception& e) {
    std::cerr<<"Studio flow failed. "<<e.what()<<'\n';
    return 1;
}
