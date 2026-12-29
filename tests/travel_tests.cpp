// Exercise the real desktop player clock, projection and input without opening
// a window. An optional .gif path records the same unmodified Port Sable run.
#include "rts_player_win.cpp"
#include "game_book.hpp"

#include <wincodec.h>
#include <wrl/client.h>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
using namespace sy;
using namespace sy::rts;
using namespace std::chrono_literals;
using Microsoft::WRL::ComPtr;

void require(bool ok,const std::string& why) {
    if(!ok) throw std::runtime_error(why);
}
void check(HRESULT hr,const char* what) {
    if(FAILED(hr)) throw std::runtime_error(std::string(what)+" HRESULT "+std::to_string(hr));
}

// WIC writes a true 25 fps sequence from a 1:1 crop of the battlefield.
// Use one palette across the loop and only encode changed rectangles.
struct Recorder {
    static constexpr int width=640,height=360;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICPalette> palette;
    std::vector<BYTE> previous;
    explicit Recorder(const wchar_t* filename) {
        require(!std::filesystem::exists(filename),"Choose an unused GIF filename.");
        check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&factory)),"Create WIC factory");
        check(factory->CreateStream(&stream),"Create WIC stream");
        check(stream->InitializeFromFilename(filename,GENERIC_WRITE),"Open GIF");
        check(factory->CreateEncoder(GUID_ContainerFormatGif,nullptr,&encoder),"Create GIF encoder");
        check(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache),"Initialize encoder");
        ComPtr<IWICMetadataQueryWriter> tags;
        check(encoder->GetMetadataQueryWriter(&tags),"Open loop metadata");
        BYTE app[]="NETSCAPE2.0", loop[]{3,1,0,0,0};
        PROPVARIANT v{};
        v.vt=VT_UI1|VT_VECTOR;
        v.caub={11,app};
        check(tags->SetMetadataByName(L"/appext/application",&v),"Set loop extension");
        v.caub={5,loop};
        check(tags->SetMetadataByName(L"/appext/data",&v),"Set repeat count");
    }
    void capture(Match& player) {
        player.draw_battle(player.surface.dc);
        GdiFlush();
        const auto& s=player.surface;
        const int x=(player.board.right-width)/2, y=(player.board.top+player.board.bottom-height)/2;
        ComPtr<IWICBitmap> bgr;
        check(factory->CreateBitmapFromMemory(width,height,GUID_WICPixelFormat32bppBGR,s.width*4,
            s.width*height*4,reinterpret_cast<BYTE*>(s.pixels+s.width*y+x),&bgr),"Read framebuffer");
        if(!palette) {
            check(factory->CreatePalette(&palette),"Create palette");
            check(palette->InitializeFromBitmap(bgr.Get(),255,FALSE),"Sample palette");
            WICColor colors[256]{};
            UINT found{};
            check(palette->GetColors(255,colors,&found),"Read palette");
            ComPtr<IWICPalette> global;
            check(factory->CreatePalette(&global),"Create GIF palette");
            check(global->InitializeCustom(colors,256),"Add transparent index");
            check(encoder->SetPalette(global.Get()),"Set global palette");
        }
        ComPtr<IWICFormatConverter> indexed;
        check(factory->CreateFormatConverter(&indexed),"Create converter");
        check(indexed->Initialize(bgr.Get(),GUID_WICPixelFormat8bppIndexed,WICBitmapDitherTypeNone,
            palette.Get(),0.,WICBitmapPaletteTypeCustom),"Quantize");
        std::vector<BYTE> data(width*height);
        check(indexed->CopyPixels(nullptr,width,UINT(data.size()),data.data()),"Read indices");
        int l=0,t=0,r=width,b=height;
        if(!previous.empty()) {
            l=width;t=height;r=b=0;
            for(int j=0;j<height;++j)for(int i=0;i<width;++i) {
                if(data[j*width+i]==previous[j*width+i])continue;
                l=std::min(l,i);t=std::min(t,j);r=std::max(r,i+1);b=std::max(b,j+1);
            }
            if(!r){l=t=0;r=b=1;}
        }
        ComPtr<IWICBitmapFrameEncode> frame;
        check(encoder->CreateNewFrame(&frame,nullptr),"Create frame");
        check(frame->Initialize(nullptr),"Initialize frame");
        check(frame->SetSize(r-l,b-t),"Set frame bounds");
        auto format=GUID_WICPixelFormat8bppIndexed;
        check(frame->SetPixelFormat(&format),"Set format");
        ComPtr<IWICMetadataQueryWriter> tags;
        check(frame->GetMetadataQueryWriter(&tags),"Get frame metadata");
        const auto tag=[&](LPCWSTR key,int number){
            PROPVARIANT v{};v.vt=VT_UI2;v.uiVal=USHORT(number);
            check(tags->SetMetadataByName(key,&v),"Set frame metadata");
        };
        tag(L"/grctlext/Delay",4);
        tag(L"/imgdesc/Left",l);
        tag(L"/imgdesc/Top",t);
        PROPVARIANT v{};
        v.vt=VT_UI1;v.bVal=1;
        check(tags->SetMetadataByName(L"/grctlext/Disposal",&v),"Keep previous frame");
        if(!previous.empty()) {
            v.bVal=255;
            check(tags->SetMetadataByName(L"/grctlext/TransparentColorIndex",&v),"Transparent index");
            v.vt=VT_BOOL;v.boolVal=VARIANT_TRUE;
            check(tags->SetMetadataByName(L"/grctlext/TransparencyFlag",&v),"Enable delta transparency");
        }
        // Pack delta rows without exposing padding at the end of the bitmap.
        std::vector<BYTE> rectangle((r-l)*(b-t));
        for(int j=t;j<b;++j)for(int i=l;i<r;++i){
            const auto at=j*width+i;
            rectangle[(j-t)*(r-l)+(i-l)]=!previous.empty()&&previous[at]==data[at]?255:data[at];
        }
        check(frame->WritePixels(b-t,r-l,UINT(rectangle.size()),rectangle.data()),"Write delta");
        check(frame->Commit(),"Commit frame");
        previous=std::move(data);
    }
};

void configure(Match& player) {
    player.sound.set_enabled(false);
    player.board=Match::layout(1440,900);
    require(player.surface.resize(1440,900),"No framebuffer.");
    player.reset();
    player.camera={0,0,230};
    player.view.center_cell(player.board,player.map,player.camera,{21,24});
}

Id kite(const Match& game) {
    for(const auto& e:game.state().entities)
        if(e.side==human&&e.type==6&&e.cell==Cell{17,24})return e.id;
    throw std::runtime_error("Missing starting Kite.");
}
void command(Match& player,Id actor,Cell goal) {
    player.choose({actor},false,false);
    player.direct(player.center(goal));
    const auto& e=*player.unit(actor);
    require(e.action==Command::move && e.destination==goal,"Player rejected the movement order.");
    require(e.cell==Cell{17,24}&&e.x256==17*256&&e.y256==24*256,"Order immediately moved the unit.");
    if(player.paused)player.activate(Button::pause);
}

void stock_run(const wchar_t* output) {
    auto sample=book::level(0,2);
    const auto& def=*sample.project.skirmish;
    SpriteBank bank;
    Match game(nullptr,sample.project,sample.look,bank,def);
    configure(game);
    const Id actor=kite(game);
    const Cell target{26,24}; // Stationary Strider at (19,24) forces a detour.
    command(game,actor,target);
    World reference(sample.project,def);
    std::string reason;
    require(reference.issue(human,{Command::move,actor,target},reason),reason);
    std::optional<Recorder> recorder;
    if(output)recorder.emplace(output);
    const auto start=game.last;
    auto last=game.anchor_of(*game.unit(actor));
    int changed=0,inbetween=0,arrival=-1;
    bool detour=false;
    for(int ms=0;ms<=4600;ms+=10) {
        const int before=game.state().tick;
        game.tick(start+std::chrono::milliseconds(ms));
        require(game.state().tick==ms/50,"Clock drift in the 1x player.");
        if(before!=game.state().tick)reference.step();
        const auto& e=*game.unit(actor);
        const auto at=game.anchor_of(e);
        const auto world=game.travel.position(game.map,e);
        require(std::abs(at.x-last.x)<=3 && std::abs(at.y-last.y)<=2,"A displayed frame jumped.");
        if(at.x!=last.x||at.y!=last.y) {
            ++changed;
            if(before==game.state().tick)++inbetween;
        }
        last=at;
        if(std::abs(world.y-24.)>.8)detour=true;
        require(world.distance2({19,24,0})>.2,"Renderer crossed the blocking walker.");
        if(e.cell==target&&arrival<0)arrival=ms;
        if(ms==340) {
            require(game.under_cursor(at)==actor,"The moving vehicle could not be picked.");
            auto frozen=game.anchor_of(e);
            game.synchronize();
            auto again=game.anchor_of(e);
            require(frozen.x==again.x&&frozen.y==again.y,"Refresh discarded movement.");
        }
        if(ms%40==0 && recorder)recorder->capture(game);
        if(ms%500==0) {
            game.draw_battle(game.surface.dc);
            require(game.game->checksum()==reference.checksum(),"Presentation affected simulation.");
        }
    }
    if(recorder)check(recorder->encoder->Commit(),"Finalize GIF");
    require(changed>180&&inbetween>100&&detour,"No visible travel along the route.");
    require(arrival>=3400 && arrival<=4500,"Unexpected travel duration.");
    require(last.x==game.center(target).x && last.y==game.center(target).y,"Wrong final anchor.");
    std::cout<<"Port Sable: arrival "<<arrival<<" ms, "<<changed<<" anchor changes, "
             <<inbetween<<" between ticks, checksum "<<game.game->checksum()<<".\n";
}

void speed_and_terrain() {
    auto sample=book::level(0,0);
    const auto& def=*sample.project.skirmish;
    SpriteBank bank;
    Match game(nullptr,sample.project,sample.look,bank,def);
    configure(game);
    for(int rate:{1,2,4}) {
        game.reset();
        const auto id=kite(game);
        command(game,id,{26,24});
        game.half_steps=rate;
        const auto start=game.last;
        for(int ms=5;ms<=500;ms+=5) game.tick(start+std::chrono::milliseconds(ms));
        require(game.state().tick==rate*5,"Incorrect game speed.");
        game.paused=true;
        const auto at=game.anchor_of(*game.unit(id));
        game.tick(start+1500ms);
        const auto held=game.anchor_of(*game.unit(id));
        require(at.x==held.x&&at.y==held.y && game.state().tick==rate*5,"Paused motion advanced.");
        game.paused=false;
        game.tick(start+1800ms);
        require(game.state().tick<=rate*5+2,"Long paint skipped an entire trip.");
    }
    Entity unit{};
    unit.id=99;unit.cell={6,6};unit.x256=unit.y256=6*256;
    sample.project.terrain[sample.project.index({6,6})].elevation=1;
    sample.project.terrain[sample.project.index({7,6})].elevation=2;
    TravelView view;
    view.record(sample.project,unit,1);
    unit.x256+=128;
    view.record(sample.project,unit,2);
    view.fraction=.5;
    auto here=view.position(sample.project,unit);
    require(here.x==6.25&&here.z==1.25,"Slope position snapped to an endpoint.");
    view.finish(3);
    unit.x256=20*256;unit.cell={20,6};
    view.record(sample.project,unit,4);
    require(view.position(sample.project,unit).x==20,"Interpolated from hidden location.");
}

void network_catch_up() {
    auto sample=book::level(0,0);
    auto& def=*sample.project.skirmish;
    def.duel=true;
    def.fog=false;
    SpriteBank bank;
    Match guest(nullptr,sample.project,sample.look,bank,def);
    configure(guest);
    const auto id=kite(guest);
    guest.network=2;
    World reference(sample.project,def);
    Duel host;
    require(host.open(true,reference,"127.0.0.1",0),host.status());
    require(guest.duel.open(false,*guest.game,"127.0.0.1",host.port()),guest.duel.status());
    const auto timeout=Clock::now()+5s;
    auto pump=[&] {
        require(Clock::now()<timeout,"Guest timed out.");
        require(host.poll(),host.status());
        require(guest.duel.poll(),guest.duel.status());
        std::this_thread::sleep_for(1ms);
    };
    while(!host.running()||!guest.duel.running())pump();
    std::string reason;
    require(host.submit({Command::move,id,{26,24}},reason),reason);
    for(int i=0;i<12;++i)require(host.advance(reference),host.status());
    while(guest.state().tick<reference.state().tick) {
        pump();
        const auto before=guest.state().tick;
        guest.tick(guest.last+16ms);
        require(guest.state().tick-before<=3,"Guest consumed the whole queued trip between draws.");
    }
    require(guest.game->checksum()==reference.checksum(),"Guest motion changed authoritative checksums.");
    const auto& vehicle=*guest.unit(id);
    guest.tick(guest.last+100ms);
    auto end=guest.travel.position(guest.map,vehicle);
    require(end.x==vehicle.x256/256. && end.y==vehicle.y256/256.,"Guest extrapolated past the last packet.");
}
}

int wmain(int argc,wchar_t** argv) {
    if(FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)))return 2;
    int result=0;
    try {
        stock_run(argc==2?argv[1]:nullptr);
        speed_and_terrain();
        network_catch_up();
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';result=1;}
    CoUninitialize();
    return result;
}
