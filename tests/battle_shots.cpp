// Offscreen render regression and example gallery. Include the private player
// surface here so these views cannot drift from the shipped HUD and camera.
// The CMake target links the static desktop dependencies without opening a window.
#include "rts_player_win.cpp"
#include "game_book.hpp"
#include <wincodec.h>
#include <wrl/client.h>
#include <iostream>
#include <stdexcept>

namespace {
using namespace sy;
using namespace sy::rts;
namespace fs=std::filesystem;
using Microsoft::WRL::ComPtr;
void expect(bool result, const char* label) {
    if (!result) throw std::runtime_error(label);
}
void image(const wchar_t* path, Match& match) {
    const auto width=match.surface.width, height=match.surface.height;
    match.buttons.clear();
    match.draw_battle(match.surface.dc);
    match.draw_hud(match.surface.dc);
    GdiFlush();
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> props;
    expect(SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&factory))),"wic");
    expect(SUCCEEDED(factory->CreateStream(&stream)),"stream");
    expect(SUCCEEDED(stream->InitializeFromFilename(path,GENERIC_WRITE)),"stream initialize");
    expect(SUCCEEDED(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder)),"encoder");
    expect(SUCCEEDED(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache)),"encoder initialize");
    expect(SUCCEEDED(encoder->CreateNewFrame(&frame,&props)),"frame");
    expect(SUCCEEDED(frame->Initialize(props.Get())),"frame initialize");
    expect(SUCCEEDED(frame->SetSize(width,height)),"size");
    auto fmt = GUID_WICPixelFormat24bppBGR;
    expect(SUCCEEDED(frame->SetPixelFormat(&fmt)),"format");
    expect(fmt == GUID_WICPixelFormat24bppBGR,"format changed");
    std::vector<BYTE> pixels(width*height*3);
    for (int i=0; i<width*height; ++i)
      for (int k=0;k<3;++k) pixels[i*3+k] = BYTE(match.surface.pixels[i]>>(k*8));
    expect(SUCCEEDED(frame->WritePixels(height, width*3,width*height*3,pixels.data())),"write");
    expect(SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit()),"commit");
}

const Entity* ally(const Match& game, Id type, int ordinal=0) {
    for (auto& e : game.state().entities)
        if (e.side==human && e.type==type && e.hp && !ordinal--) return &e;
    return nullptr;
}

Id id_of(const Match& game, Id type) {
    const auto* e=ally(game,type);
    if (!e) throw std::runtime_error("Expected player asset "+std::to_string(type));
    return e->id;
}

void submit(Match& game, Order order) {
    std::string reason;
    if (!game.issue_order(order,reason)) throw std::runtime_error("Scripted order rejected. "+reason);
}

// Advance one simulation tick independently of monitor refresh or wall time.
// Only real, visible shot events produce tracers, using the player's lifetime.
void advance(Match& game) {
    game.game->step();
    game.combat_fx();
    game.synchronize();
}

void at(Match& game, int end_tick) {
    while (game.playing() && game.state().tick<end_tick) advance(game);
    expect(game.playing(),"Match ended before the intended frame");
}

void save(const fs::path& root, const char* name, Match& game, Cell center, int zoom=230,
          std::optional<Cell> cursor=std::nullopt) {
    game.synchronize();
    game.camera={0,0,zoom};
    game.view.center_cell(game.board,game.map,game.camera,center);
    if (cursor) {
        game.mouse=game.center(*cursor);
        std::string why;
        expect(game.view.pick(game.board,game.map,game.camera,game.mouse)==cursor,"Placement pick mismatch");
        expect(game.game->can_issue(human,{Command::build,0,*cursor,game.placement},why),"No valid building preview");
    }
    game.until={};
    game.marker.reset();
    const auto checksum=game.game->checksum();
    auto file=root/name;
    image(file.c_str(),game);
    expect(checksum==game.game->checksum(),"Renderer changed match state");
    std::cout<<name<<" tick="<<game.state().tick<<" checksum="<<checksum
             <<" harvested="<<game.cash().harvested<<" produced="<<game.cash().produced
             <<" flashes="<<game.flashes.size()<<'\n';
}

void scene(int stage, const fs::path& folder) {
    auto source=book::level(0,stage);
    const auto& def=*source.project.skirmish;
    SpriteBank sprites;
    Match match(nullptr,source.project,source.look,sprites,def);
    match.sound.set_enabled(false);
    match.board=Match::layout(1440,900);
    expect(match.surface.resize(1440,900),"Unable to allocate an offscreen frame");
    match.reset();
    const auto factory=id_of(match,4);
    submit(match,{Command::harvest,id_of(match,5),def.deposits.front().cell});
    match.activate(Button::pause);
    if (stage==0) {
        for (auto type : {6u,13u,9u,8u}) submit(match,{Command::train,factory,{},type});
        submit(match,{Command::build,0,{8,24},7});
        submit(match,{Command::build,0,{14,20},2});
        at(match,139);
        match.choose({factory},false,false);
        expect(match.cash().harvested>0 && match.cash().produced>0,"The economy did not start");
        save(folder,"Glass-Divide.png",match,{15,21});
        match.activate(Button::structures);
        match.activate(Button::recipe,7);
        save(folder,"Glass-Construction.png",match,{18,22},250,Cell{22,21});
    } else if (stage==2) {
        // A water launch requires a completed coastal factory.
        submit(match,{Command::build,0,{11,27},4});
        submit(match,{Command::build,0,{16,27},7});
        submit(match,{Command::move,id_of(match,9),{17,32}});
        submit(match,{Command::train,factory,{},11});
        at(match,171);
        auto* dock=ally(match,4,1);
        expect(dock && !dock->construction,"No coastal factory");
        const auto dock_id=dock->id;
        submit(match,{Command::train,dock_id,{},15});
        submit(match,{Command::train,dock_id,{},15});
        at(match,244);
        match.choose({dock_id},false,false);
        match.first=3;
        save(folder,"Port-Sable.png",match,{14,26});
    } else {
        const int cx=match.map.width/2, cy=match.map.height/2;
        std::vector<Id> attackers;
        for (const auto& unit : match.state().entities)
            if (unit.side==human && match.type(unit.type).role==Role::fighter)
                attackers.push_back(unit.id);
        if (stage==1) {
            const auto column=plan_skirmish_move(match.map,def,match.state(),attackers,{cx,cy});
            for (const auto& order : column) submit(match,{Command::move,order.actor,order.destination});
        } else {
            constexpr Cell posts[]={{23,24},{22,26},{21,24},{24,19},{20,23},{24,21},{19,21}};
            expect(attackers.size()==std::size(posts),"Unexpected defending force");
            for (std::size_t i=0;i<attackers.size();++i)
                submit(match,{Command::move,attackers[i],posts[i]});
        }
        submit(match,{Command::train,factory,{},9});
        submit(match,{Command::train,factory,{},12});
        if (stage==3) submit(match,{Command::build,0,{23,22},7});
        // Contact at the crossing in winter, or at our forward post in the desert.
        for (int n=0; n<750 && match.playing(); ++n) {
            advance(match);
            if (match.flashes.size()>= (stage==1 ? 3u:6u)) break;
        }
        expect(match.playing() && !match.flashes.empty(),"Missing combat");
        if (stage==1) {
            if (auto* air=ally(match,9)) match.choose({air->id},false,false);
            match.activate(Button::units);
            save(folder,"Ice-Locks.png",match,{cx-3,cy-2});
        } else {
            auto* guard=ally(match,7,2);
            expect(guard && !guard->construction,"Missing forward guard");
            match.choose({guard->id},false,false);
            save(folder,"Crown-Ridge.png",match,{20,21});
        }
    }
}
} // namespace

int wmain(int argc,wchar_t** argv) {
    if (argc!=2 && argc!=3) {
        std::cerr<<"Usage: BattleShots.exe <output directory>\n";
        return 2;
    }
    if (FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))) return 3;
    int result=0;
    try {
        std::filesystem::path root=argv[1];
        std::filesystem::create_directories(root);
        if(argc==3&&std::wstring_view(argv[2])==L"--review"){
            auto a=book::level(0,2);SpriteBank sprites;
            Match m(nullptr,a.project,a.look,sprites,*a.project.skirmish);
            for(auto [w,h]:{std::pair{960,555},std::pair{1280,680},std::pair{1920,1080}}){
                m.board=Match::layout(w,h);
                expect(m.surface.resize(w,h),"Cannot render review frame");
                m.reset();m.sound.set_enabled(false);m.view.center_cell(m.board,m.map,m.camera,{15,22});
                m.activate(Button::units);
                m.choose({id_of(m,5),id_of(m,6)},false,true);
                m.mouse=m.anchor_of(*m.primary());
                auto file=root/(std::to_string(w)+"-orders.png");
                image(file.c_str(),m);
                m.key(VK_F1);
                file=root/(std::to_string(w)+"-menu.png");
                image(file.c_str(),m);
            }
        }else for (int stage : {0,2,1,3}) scene(stage,root);
    } catch (const std::exception& error) {
        std::cerr<<error.what()<<'\n';
        result=1;
    }
    CoUninitialize();
    return result;
}
