#include "arsenal.hpp"
#include "rts_behaviors.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace {
using namespace sy;
using namespace sy::art;
void check(bool ok,const char* detail) {
    if(!ok) throw std::runtime_error(detail);
}
struct Surface {
    int w,h;
    HDC dc=CreateCompatibleDC(nullptr);
    BITMAPINFO info{};
    HBITMAP bitmap{};
    void* bytes{};
    HGDIOBJ old{};
    Surface(int width,int height):w(width),h(height) {
        info.bmiHeader={sizeof(BITMAPINFOHEADER),width,-height,1,32,BI_RGB};
        bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bytes,nullptr,0);
        check(dc && bitmap && bytes,"Cannot allocate an offscreen test surface.");
        old=SelectObject(dc,bitmap);
    }
    ~Surface() { SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc); }
    std::uint32_t* data() { return static_cast<std::uint32_t*>(bytes); }
    void clear() {
        GdiFlush();std::fill_n(data(),w*h,0u);
    }
    void save(const std::filesystem::path& path) {
        GdiFlush();
        std::ofstream out(path,std::ios::binary);
        BITMAPFILEHEADER file{0x4d42,DWORD(54+4*w*h),0,0,54};
        out.write(reinterpret_cast<const char*>(&file),sizeof(file));
        out.write(reinterpret_cast<const char*>(&info.bmiHeader),sizeof(BITMAPINFOHEADER));
        out.write(static_cast<const char*>(bytes),4*w*h);
        check(bool(out),"Cannot save the requested BMP sample sheet.");
    }
    std::uint64_t coverage{};
    std::uint64_t sample(int id,int team=0,int heading=0,int frame=0,int size=32) {
        clear();
        draw_model(dc,id,team,heading,w/2,h*2/3,size,frame);
        GdiFlush();
        std::uint64_t digest=14695981039346656037ull;
        coverage=digest;
        int pixels=0;
        for(int i=0;i<w*h;++i) {
            auto p=data()[i];
            if(p) {
                digest=(digest^p)*1099511628211ull;
                digest=(digest^std::uint64_t(i))*1099511628211ull;
                // Geometry and shadow coverage alone, ignoring every color.
                coverage=(coverage^(p>>24))*1099511628211ull;
                coverage=(coverage^std::uint64_t(i))*1099511628211ull;
                ++pixels;
            }
        }
        check(pixels>24,"Empty or undersized model output.");
        return digest;
    }
};

void contact_sheet(const std::filesystem::path& path) {
    constexpr int families=model_count/models_per_family;
    Surface s(1440,154*families+42);
    std::fill_n(s.data(),s.w*s.h,0x101820u);
    SetBkMode(s.dc,TRANSPARENT);
    HFONT font=CreateFontW(-14,0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Segoe UI");
    auto old=SelectObject(s.dc,font);
    SetTextColor(s.dc,RGB(122,240,218));
    constexpr char title[]="SWITCHYARD     /     80 MODEL BASES     /     EACH AVAILABLE IN 64 MODULAR VARIATIONS";
    TextOutA(s.dc,17,12,title,int(sizeof(title))-1);
    for(int row=0;row<families;++row) for(int col=0;col<8;++col) {
        int id=1+row*models_per_family+col+8*((row+col*5)%8)+64*((row+col*7)%8);
        const int x=col*180,y=42+row*154;
        const RECT r{x+3,y,x+178,y+149};
        SetDCBrushColor(s.dc,row%2 ? RGB(44,56,64):RGB(36,48,58));
        FillRect(s.dc,&r,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        const auto save=SaveDC(s.dc);
        IntersectClipRect(s.dc,r.left,r.top,r.right,r.bottom);
        draw_model(s.dc,id,col%2,col%2 ? 2:0,x+90,y+93,row==6 || row>=8 ? 39:51,0);
        RestoreDC(s.dc,save);
        SetTextColor(s.dc,RGB(200,216,225));
        RECT label{x+4,y+120,x+177,y+146};
        auto name=model_name(id);
        DrawTextA(s.dc,name.c_str(),int(name.size()),&label,DT_SINGLELINE|DT_VCENTER|DT_CENTER);
    }
    SelectObject(s.dc,old); DeleteObject(font);
    s.save(path);
}
} // namespace

int wmain(int argc,wchar_t** argv) try {
    check(argc<=2,"Usage: arsenal_tests.exe [sample-sheet.bmp]");
    Surface s(192,156);
    std::unordered_set<std::string> names,families;
    std::unordered_map<std::uint64_t,int> digests,coverage;
    const auto start=std::chrono::steady_clock::now();
    const auto handles=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
    const auto first=s.sample(1);
    int duplicates=0;
    for(int id=1;id<=model_count;++id) {
        auto name=model_name(id),family=model_family(id);
        check(!name.empty() && names.emplace(name).second,"Duplicate or empty model name.");
        check(!family.empty() && family!="Automatic","Missing family.");
        families.insert(family);
        auto [where,unique]=digests.emplace(s.sample(id),id);
        if(!unique && ++duplicates<=10) std::cerr<<"Duplicate ID "<<id<<" and "<<where->second<<'\n';
        auto [other,distinct]=coverage.emplace(s.coverage,id);
        if(!distinct && ++duplicates<=10) std::cerr<<"Duplicate coverage "<<id<<" and "<<other->second<<'\n';
    }
    std::cout<<names.size()<<" models, "<<families.size()<<" families, "<<digests.size()
             <<" unique gameplay rasters, "<<coverage.size()<<" unique coverage masks in "
             <<std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count()<<" s\n";
    check(families.size()==model_count/models_per_family,"Incorrect family coverage.");
    check(!duplicates,"Two IDs produced the same gameplay image.");
    check(GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS)<=handles+400,"Cache did not bound GDI resources.");
    check(first==s.sample(1),"Unstable bake after cache eviction.");
    check(first!=s.sample(1,1),"Team remap failed.");
    for(int id:{1,513,1067,1543,2049,2561,3177,4097}) {
        std::unordered_set<std::uint64_t> rotations;
        for(int i=0;i<8;++i) {
            rotations.insert(s.sample(id,0,i));
            const auto p=fit_model(id,i,{8,8,160,146},78);
            check(p.x>=8 && p.x<=160 && p.y>=8 && p.y<=146 && p.half>0 && p.half<=78,
                  "Preview placement outside the requested rectangle.");
        }
        check(rotations.size()==8,"Missing facing.");
        check(s.sample(id)==s.sample(id,0,8),"Facing did not wrap.");
        check(s.sample(id,0,0,0,16)!=s.sample(id,0,0,0,72),"Scale was ignored.");
    }
    for(int id:{1067,1543,2561})
        check(s.sample(id)!=s.sample(id,0,0,5),"Animation did not update the sprite.");
    for(int i=0;i<=int(rts::Role::turret);++i) {
        rts::Type t{};
        t.role=rts::Role(i);
        check(default_model(t)>=1 && default_model(t)<=model_count,"Invalid role default.");
    }
    rts::Type fighter{};
    fighter.role=rts::Role::fighter;
    for(auto travel:{rts::Travel::air,rts::Travel::naval,rts::Travel::amphibious}) {
        fighter.behavior=rts::with_behavior_choice(0,4,int(travel));
        const auto expected=travel==rts::Travel::air ? "Aircraft":travel==rts::Travel::naval ? "Naval":"Armor";
        check(model_family(default_model(fighter))==expected,"Automatic model did not follow travel mode.");
    }
    s.clear();
    draw_model(s.dc,model_count+1,0,0,90,78,32,0);
    draw_model(s.dc,-1,0,0,90,78,32,0);
    draw_model(s.dc,1,0,0,90,78,0,0);
    GdiFlush();
    check(std::none_of(s.data(),s.data()+s.w*s.h,[](auto c) { return c!=0; }),"Out-of-range draw wrote pixels.");
    if(argc==2) contact_sheet(argv[1]);
    return 0;
} catch(const std::exception& e) {
    std::cerr<<e.what()<<'\n';return 1;
}
