// Headless captures use the Studio and player drawing entry points directly.
// Rendering never creates a window or injects desktop input.
#include "catalog_win.hpp"
#include "content.hpp"
#include "menu_win.hpp"
#include "studio_win.hpp"

#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
using namespace sy;
using Microsoft::WRL::ComPtr;
namespace fs=std::filesystem;

void insist(bool ok,const std::string& reason) {
    if(!ok) throw std::runtime_error(reason);
}
void check(HRESULT result,const char* step) {
    if(FAILED(result)) throw std::runtime_error(std::string(step)+" failed, HRESULT "+std::to_string(result));
}
struct Com {
    Com() { check(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"Initialize COM"); }
    ~Com() { CoUninitialize(); }
};
struct Frames {
    static constexpr int width=1440,height=900;
    RECT bounds{0,0,width,height};
    HDC dc{};
    HBITMAP bmp{};
    HGDIOBJ previous{};
    void* data{};
    fs::path out;
    ComPtr<IWICImagingFactory> factory;
    explicit Frames(fs::path folder):out(std::move(folder)) {
        fs::create_directories(out);
        check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
                               IID_PPV_ARGS(&factory)),"Create image factory");
        BITMAPINFO info{};
        info.bmiHeader={sizeof(BITMAPINFOHEADER),width,-height,1,32,BI_RGB};
        dc=CreateCompatibleDC(nullptr);
        bmp=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&data,nullptr,0);
        insist(dc && bmp && data,"Cannot allocate capture surface");
        previous=SelectObject(dc,bmp);
    }
    ~Frames() { SelectObject(dc,previous);DeleteObject(bmp);DeleteDC(dc); }
    void save(const char* filename) {
        GdiFlush();
        const auto file=out/filename;
        auto pixels=static_cast<BYTE*>(data);
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapEncoder> encoder;
        ComPtr<IWICBitmapFrameEncode> frame;
        ComPtr<IWICBitmap> source;
        ComPtr<IWICFormatConverter> converter;
        check(factory->CreateBitmapFromMemory(width,height,GUID_WICPixelFormat32bppBGR,width*4,
              width*height*4,pixels,&source),"Import GDI frame");
        check(factory->CreateFormatConverter(&converter),"Create pixel converter");
        check(converter->Initialize(source.Get(),GUID_WICPixelFormat24bppBGR,WICBitmapDitherTypeNone,
              nullptr,0,WICBitmapPaletteTypeCustom),"Convert to RGB");
        check(factory->CreateStream(&stream),"Create output stream");
        check(stream->InitializeFromFilename(file.c_str(),GENERIC_WRITE),"Open PNG file");
        check(factory->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder),"Create PNG encoder");
        check(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache),"Initialize PNG encoder");
        check(encoder->CreateNewFrame(&frame,nullptr),"Create PNG frame");
        check(frame->Initialize(nullptr),"Prepare PNG frame");
        check(frame->SetSize(width,height),"Set PNG dimensions");
        check(frame->WriteSource(converter.Get(),nullptr),"Encode PNG");
        check(frame->Commit(),"Commit frame");
        check(encoder->Commit(),"Commit PNG");
        std::cout<<filename<<'\n';
    }
    void scene(const char* filename,const StarterMap& map,realm::Session& session,int choice=1,bool editing=false) {
        std::string error;
        if(!validate(map.project,error)) throw std::runtime_error(error);
        scene_preview(dc,bounds,map.project,map.look,session,choice,editing);
        save(filename);
    }
};

// Each generated workspace has a private temporary folder. The filesystem
// manifest and sidecars go through the same project loaders as the Studio.
struct Example {
    fs::path path;
    Campaign campaign;
    Example() {
        const auto token=std::to_string(GetCurrentProcessId())+"-"+
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
        auto root=fs::temp_directory_path()/("Switchyard-shots-"+token);
        std::string error;
        if(!book::create(root,4,book::titles[4],error)) throw std::runtime_error(error);
        path=root/"game.sycampaign";
        if(!load_campaign(path,campaign,error)) throw std::runtime_error(error);
        if(!validate_campaign_files(campaign,root,error)) throw std::runtime_error(error);
    }
    ~Example() {
        std::error_code ec;
        for(auto& m:campaign.missions) {
            auto file=path.parent_path()/m.project;
            fs::remove(file,ec);
            fs::remove(file.replace_extension(".sylook"),ec);
        }
        fs::remove(path.parent_path()/"title.symenu",ec);
        fs::remove(path,ec);
        fs::remove(path.parent_path(),ec);
    }
};

void workspace(Frames& gallery) {
    book_preview(gallery.dc,gallery.bounds,{},{});gallery.save("create-game.png");
    Example mixed;
    std::string error;
    CampaignProject entry;
    auto root=mixed.path.parent_path();
    if(!load_campaign_project(mixed.campaign,root,mixed.campaign.entry,entry,error)) throw std::runtime_error(error);
    MenuDocument menu;
    if(!load_menu(campaign_path(root,mixed.campaign.menu),menu,error)) throw std::runtime_error(error);
    const auto home=bind_menu(menu,{mixed.campaign.title,{},{}});
    paint_title(gallery.dc,gallery.bounds,home,false,&entry.project,&entry.look);
    gallery.save("title-screen.png");
    book_preview(gallery.dc,gallery.bounds,mixed.campaign,mixed.path,3);gallery.save("game-workspace.png");
    book_preview(gallery.dc,gallery.bounds,mixed.campaign,mixed.path,1);gallery.save("settlement-workspace.png");
}

// Reproduce a prefix of a real campaign playthrough. A refused action fails
// capture, so an outdated order file cannot silently substitute a start view.
void replay(realm::Session& session,const fs::path& proof,int chapter,int count) {
    const auto file=proof/(std::to_string(session.scene.mode)+".orders");
    std::ifstream in(file);
    insist(bool(in),"Cannot open "+file.string());
    std::string op,level;
    const auto expected="chapter"+std::to_string(chapter);
    int steps=0;
    while(in>>op) {
        if(op=="level") { in>>level;continue; }
        if(op=="finish") { level.clear();continue; }
        int kind=-1;
        Cell cell{};
        if(op!="next") {
            if(op=="build") in>>kind;
            else insist(op=="use","Unexpected scene order "+op);
            insist(bool(in>>cell.x>>cell.y),"Truncated scene order");
        }
        if(level!=expected) continue;
        if(op=="next") session.end_turn();
        else if(!session.interact(cell,kind)) throw std::runtime_error(session.message);
        if(++steps==count) return;
    }
    throw std::runtime_error("Missing orders for "+expected);
}
void settlement(Frames& gallery,int stage,const char* filename) {
    auto town=book::level(realm::settlement,stage);
    realm::Session game(town.project);
    auto build=[&](int role,Cell c) {
        auto& kinds=game.scene.kinds;
        auto where=std::ranges::find(kinds,role,&realm::Kind::role);
        insist(where!=kinds.end() && game.at(c)<0,"Missing building type or occupied site");
        const auto n=game.scene.pieces.size();
        if(!game.interact(c,int(where-kinds.begin()))) throw std::runtime_error(game.message);
        insist(game.scene.pieces.size()==n+1,"Building failed to appear");
    };
    using namespace realm;
    build(home,{16,14});build(home,{19,16});build(orchard,{12,19});
    build(garden,{14,17});build(market,{18,20});build(home,{22,12});
    for(int i=0;i<3;++i) game.end_turn();
    build(orchard,{16,22});build(mill,{12,16});build(home,{22,16});build(garden,{22,14});
    for(int i=0;i<3;++i) game.end_turn();
    build(home,{20,22});build(garden,{16,20});build(orchard,{23,21});
    build(home,{19,12});build(market,{23,17});
    insist(!game.result && game.population>0,"Expected a growing settlement");
    gallery.scene(filename,town,game,5);
}
void scenes(Frames& gallery,const fs::path& proof) {
    auto party=book::level(realm::adventure,0);
    realm::Session explore(party.project);
    gallery.scene("level-editor.png",party,explore,3,true);
    replay(explore,proof,1,1);
    gallery.scene("party.png",party,explore);
    auto mesa=book::level(realm::adventure,1);
    realm::Session stones(mesa.project);
    replay(stones,proof,2,3);
    gallery.scene("relics.png",mesa,stones);
    auto snow=book::level(realm::tactics,1);
    realm::Session turn(snow.project);
    replay(turn,proof,2,2);
    gallery.scene("tactics.png",snow,turn);
    auto first=book::level(realm::settlement,0);
    realm::Session charter(first.project);
    replay(charter,proof,1,7);
    gallery.scene("charter.png",first,charter,1);
    settlement(gallery,1,"settlement.png");
    settlement(gallery,2,"winter-town.png");
}
void library(Frames& gallery) {
    auto front=book::level(0,0);
    const auto& types=front.project.skirmish->types;
    auto show=[&](rts::Id id,const char* filename) {
        auto where=std::ranges::find(types,id,&rts::Type::id);
        insist(where!=types.end(),"Missing loadout "+std::to_string(id));
        paint_catalog(gallery.dc,gallery.bounds,&*where,0);
        gallery.save(filename);
    };
    show(12,"model-library.png");
    show(9,"aircraft-library.png");
    show(1,"structure-library.png");
    paint_catalog(gallery.dc,gallery.bounds,nullptr,799);gallery.save("terrain-library.png");
}
} // namespace

int wmain(int argc,wchar_t** argv) try {
    insist(argc==2 || argc==3,"Usage: world_shots.exe output-directory [proof-directory]");
    Com com;
    const auto proof=argc==3 ? fs::path(argv[2]):fs::path(__FILE__).parent_path().parent_path()/"proof";
    Frames gallery(argv[1]);
    workspace(gallery);
    scenes(gallery,proof);
    library(gallery);
    auto island=book::level(realm::custom,0);
    realm::Session nia(island.project);
    insist(nia.interact({14,17})&&nia.interact({16,12})&&nia.interact({21,17})&&nia.at({25,18})<0,"Locked crossing");
    gallery.scene("lighthouse.png",island,nia);
    auto winter=book::level(realm::custom,2);
    story_preview(gallery.dc,gallery.bounds,winter.project,winter.look,6);
    gallery.save("story-editor.png");
    return 0;
} catch(const std::exception& e) {
    std::cerr<<"World captures failed. "<<e.what()<<'\n';return 1;
}
