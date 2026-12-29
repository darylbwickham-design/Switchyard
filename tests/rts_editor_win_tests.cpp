// Exercise the actual Win32 controls in a message-only host. Desktop input,
// foreground focus, top-level windows and physical displays are never used.
#include "rts_editor_win.hpp"
#include "rts_player_win.hpp"
#include "starter.hpp"
#include "content.hpp"
#include <windowsx.h>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {
LONG work_width{}, work_height{};
bool accepted{}, allow_confirm{}, unexpected_prompt{};
HWND ignore_focus(HWND w) { return w; }
HWND no_capture() { return nullptr; }
BOOL no_release() { return TRUE; }
BOOL record_close(HWND, INT_PTR code) { accepted=code==IDOK; return TRUE; }
int test_prompt(HWND, const wchar_t*, const wchar_t*, UINT flags) {
    if (allow_confirm && (flags & MB_TYPEMASK)==MB_YESNO) {
        allow_confirm=false;
        return IDYES;
    }
    unexpected_prompt=true;
    return IDNO;
}
BOOL fake_work_area(HMONITOR, LPMONITORINFO display) {
    display->rcWork = {0,0,work_width,work_height};
    return TRUE;
}
}

// Use the production procedure, substituting only its desktop-facing calls.
#define rts_ui tested_rts_ui
#define edit_rts test_edit_rts
#define SetFocus ignore_focus
#define SetCapture ignore_focus
#define GetCapture no_capture
#define ReleaseCapture no_release
#define EndDialog record_close
#define MessageBoxW test_prompt
#define MonitorFromWindow(window,flags) nullptr
#define GetMonitorInfoW fake_work_area
#include "rts_editor_win.cpp"
#undef GetMonitorInfoW
#undef MonitorFromWindow
#undef MessageBoxW
#undef EndDialog
#undef ReleaseCapture
#undef GetCapture
#undef SetCapture
#undef SetFocus
#undef edit_rts
#undef rts_ui

namespace {
using namespace sy;
using namespace sy::tested_rts_ui;
namespace fs = std::filesystem;
constexpr auto class_name=L"Switchyard.RTS.Editor.Tests";
void require(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error(what);
}
LRESULT CALLBACK test_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_INITDIALOG: case WM_COMMAND: case WM_DRAWITEM:
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MOUSEMOVE:
        return dialog_proc(w,msg,wp,lp);
    default: return DefWindowProcW(w,msg,wp,lp);
    }
}
struct Host {
    HWND w{CreateWindowExW(0,class_name,L"",WS_CHILD,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr)};
    SpriteBank sprites;
    Editor editor;
    Host(const StarterMap& source, std::optional<Definition>& draft)
        : editor(source.project,source.look,sprites,draft) {
        require(w && !IsWindowVisible(w),"Could not open a hidden test host.");
        accepted=unexpected_prompt=allow_confirm=false;
        SendMessageW(w,WM_INITDIALOG,0,reinterpret_cast<LPARAM>(&editor));
        require(!unexpected_prompt && !IsWindowVisible(w),"RTS editor initialization failed.");
    }
    Host(const Host&)=delete;
    ~Host() { SetWindowLongPtrW(w,DWLP_USER,0); DestroyWindow(w); }
    HWND control(int id) const {
        HWND c=GetDlgItem(w,id);
        require(c && (GetWindowLongPtrW(c,GWL_STYLE)&WS_VISIBLE) && IsWindowEnabled(c),
                "Unavailable control "+std::to_string(id)+"   "+utf8(editor.message));
        return c;
    }
    void click(int id, bool confirm=false) const {
        allow_confirm=confirm;
        SendMessageW(control(id),BM_CLICK,0,0);
        require(!unexpected_prompt && !allow_confirm,"Unexpected dialog from control "+std::to_string(id));
    }
    void type(int id, const Text& input) const {
        auto c=control(id);
        SendMessageW(c,EM_SETSEL,0,-1);
        SendMessageW(c,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(input.c_str()));
        require(read_title(c)==input,"Native edit truncated text.");
    }
    void choose(int id, int index) const {
        auto c=control(id);
        require(index>=0 && SendMessageW(c,CB_SETCURSEL,index,0)==index,"Combo option missing.");
        SendMessageW(w,WM_COMMAND,MAKEWPARAM(id,CBN_SELCHANGE),reinterpret_cast<LPARAM>(c));
    }
    void map_click(Cell cell, bool inspect=false) {
        auto pt=editor.view.cell_center(editor.map,editor.scene,editor.camera,cell);
        if (editor.view.pick(editor.map,editor.scene,editor.camera,pt)!=cell) {
            editor.view.center_cell(editor.map,editor.scene,editor.camera,cell);
            pt=editor.view.cell_center(editor.map,editor.scene,editor.camera,cell);
        }
        require(editor.view.pick(editor.map,editor.scene,editor.camera,pt)==cell,"Cell pick mismatch.");
        const LPARAM at=MAKELPARAM(pt.x,pt.y);
        SendMessageW(w,WM_MOUSEMOVE,0,at);
        SendMessageW(w,inspect ? WM_RBUTTONDOWN : WM_LBUTTONDOWN,inspect ? MK_RBUTTON : MK_LBUTTON,at);
    }
    void placement(int side, Cell where) {
        choose(owner_box,side);
        click(place_tool);
        const auto n=editor.definition.starts.size();
        map_click(where);
        require(editor.definition.starts.size()==n+1 && editor.definition.starts.back().side==side &&
                editor.definition.starts.back().cell==where,"Placement failed   "+utf8(editor.message));
    }
    void layout() const {
        std::vector<RECT> rects{editor.map};
        auto dc=CreateCompatibleDC(nullptr);
        require(dc!=nullptr,"Could not measure controls.");
        for (auto c=GetWindow(w,GW_CHILD); c; c=GetWindow(c,GW_HWNDNEXT)) {
            RECT r{};
            GetWindowRect(c,&r);
            MapWindowPoints(nullptr,w,reinterpret_cast<POINT*>(&r),2);
            const auto id=GetDlgCtrlID(c);
            require(r.top>=0 && r.left>=0 && r.right<=editor.width && r.bottom<=editor.height-43,
                    "Clipped control "+std::to_string(id));
            RECT intersection{};
            for (auto earlier:rects) require(!IntersectRect(&intersection,&earlier,&r),
                    "Overlapping controls at "+std::to_string(id));
            rects.push_back(r);
            wchar_t cls[32]{};
            GetClassNameW(c,cls,32);
            if (_wcsicmp(cls,L"button")==0) {
                const auto s=read_title(c);
                auto old=SelectObject(dc,editor.button_font);
                SIZE size{};
                GetTextExtentPoint32W(dc,s.data(),int(s.size()),&size);
                SelectObject(dc,old);
                require(size.cx<=r.right-r.left-3,"Button label does not fit: "+utf8(s));
            }
        }
        DeleteDC(dc);
    }
    void commit() const {
        click(check);
        require(!editor.warning,utf8(editor.message));
        click(apply);
        require(accepted,"Editor refused to apply   "+utf8(editor.message));
    }
};

Project from_empty(LONG width, LONG height) {
    work_width=width;
    work_height=height;
    auto source=make_starter(Starter::blank);
    source.project.title="North Point";
    require(!source.project.skirmish,"Expected terrain without a skirmish.");
    auto draft=source.project.skirmish;
    Host ui(source,draft);
    ui.click(blank_setup,true);
    require(ui.editor.definition.types.empty() && ui.editor.definition.starts.empty() &&
            ui.editor.definition.deposits.empty(),"Blank RTS kept previous layout.");
    ui.click(check);
    require(ui.editor.warning,"Empty definitions cannot be published.");
    ui.type(player_name,L"North Point");
    ui.type(ai_name,L"Silver Trace");
    ui.click(add_type);
    ui.type(type_name,L"Yard");
    ui.choose(role_box,int(rts::Role::headquarters));
    ui.placement(0,{11,22});
    ui.placement(1,{60,25});
    ui.click(add_type);
    ui.type(type_name,L"Motor works");
    ui.choose(role_box,int(rts::Role::factory));
    require(ui.editor.get(power)=="-20","A new factory retained generator output.");
    ui.type(power,L"-5");
    ui.choose(role_box,int(rts::Role::factory));
    require(ui.editor.get(power)=="-5","Manual power was overwritten.");
    ui.choose(prerequisite,1);
    ui.placement(0,{14,22});
    ui.placement(1,{57,25});
    ui.click(add_type);
    ui.type(type_name,L"Searcher");
    ui.choose(role_box,int(rts::Role::fighter));
    ui.choose(producer,1);
    require(ui.editor.get(power)=="0","A fighter inherited generator power.");
    ui.placement(0,{16,22});
    ui.placement(1,{55,25});
    ui.click(add_type);
    ui.type(type_name,L"Prospector");
    ui.choose(role_box,int(rts::Role::harvester));
    ui.choose(producer,1);
    require(ui.editor.get(power)=="0","A worker inherited generator power.");
    ui.type(speed,L"34");
    ui.placement(0,{17,23});
    ui.placement(1,{54,24});
    ui.click(ore_tool);
    ui.map_click({19,23});
    ui.map_click({52,24});
    ui.commit();
    require(draft && draft->types.size()==4 && draft->types[2].producer==draft->types[1].id &&
            draft->types[1].prerequisite==draft->types[0].id && draft->starts.size()==8 &&
            draft->deposits.size()==2 && draft->factions[1].name=="Silver Trace","New roster did not persist.");
    auto project=source.project;
    project.skirmish=std::move(draft);
    std::string error;
    require(validate(project,error),error);
    rts::World battle(project,*project.skirmish);
    require(battle.issue(rts::human,{rts::Command::harvest,7,{19,23}},error),error);
    require(battle.issue(rts::human,{rts::Command::train,3,{},3},error),error);
    for(int tick=0; tick<500; ++tick) battle.step();
    for(const auto& side:battle.state().sides)
        require(side.harvested>0 && side.produced>0,"A newly designed faction failed to harvest or produce.");
    return project;
}

Project authored(LONG width, LONG height) {
    work_width=width;
    work_height=height;
    auto source=make_starter(Starter::frontier);
    auto& p=source.project;
    require(p.skirmish.has_value(),"Expected the RTS template.");
    auto result=p.skirmish;
    {
        Host ui(source,result);
        ui.layout();
        ui.type(player_name,L"Flint League");
        ui.type(ai_name,L"Cinder Pact");
        ui.type(player_credits,L"1000");
        ui.type(ai_credits,L"900");
        ui.choose(type_box,6);
        ui.type(type_name,L"Ridge tower");
        ui.type(cost,L"185");
        ui.type(hp,L"325");
        ui.click(update_fields);
        ui.placement(0,{8,20});
        ui.click(move_tool);
        ui.map_click({8,21});
        ui.placement(1,{63,26});
        ui.click(ore_tool);
        ui.type(amount,L"3500");
        ui.map_click({35,4}); // Water
        require(ui.editor.warning,"Water deposit accepted.");
        ui.map_click({12,24}); // Existing headquarters
        require(ui.editor.warning,"A deposit overlapped the player's headquarters.");
        ui.map_click({17,33});
        ui.map_click({54,14});
        ui.type(amount,L"3600");
        ui.click(update_deposit);
        ui.click(undo);
        ui.click(redo);
        ui.map_click({54,14},true);
        require(read_title(ui.control(amount))==L"3600","Deposit amount did not persist.");
        ui.choose(type_box,5);
        ui.click(copy_type);
        ui.type(type_name,L"Trailbreaker");
        ui.choose(faction_box,1);
        ui.type(cost,L"205");
        ui.type(ticks,L"95");
        ui.type(hp,L"180");
        ui.type(speed,L"23");
        ui.type(range,L"5");
        ui.type(damage,L"18");
        ui.type(cooldown,L"17");
        ui.choose(producer,1);
        ui.choose(prerequisite,3);
        ui.placement(0,{10,25});
        ui.click(erase_tool);
        ui.map_click({10,25});
        ui.click(remove_type);
        ui.click(undo);
        ui.commit();
    }
    const auto& original=*p.skirmish;
    require(result && result->starts.size()==original.starts.size()+2 &&
            std::equal(original.starts.begin(),original.starts.end(),result->starts.begin()) &&
            result->starts[original.starts.size()].cell==Cell{8,21} &&
            result->deposits.size()==original.deposits.size()+2 &&
            result->deposits.back().amount==3600,"Layout did not persist.");
    require(result->types[6].cost==185 && result->types[6].hp==325 &&
            result->types.back().name=="Trailbreaker" && result->types.back().faction==0 &&
            result->types.back().producer==4 && result->types.back().prerequisite==3 &&
            result->factions[0].credits==1000 && result->factions[0].name=="Flint League",
            "Production recipe or side settings did not persist.");
    p.skirmish=std::move(result);
    std::string reason;
    if (!validate(p,reason)) throw std::runtime_error(reason);
    return p;
}
} // namespace

int wmain(int argc, wchar_t** argv) try {
    if (argc>3) throw std::runtime_error("Usage: rts_editor_win_tests.exe [new-dust.syd [new-north.syd]]");
    WNDCLASSW wc{};
    wc.lpfnWndProc=test_proc;
    wc.cbWndExtra=DLGWINDOWEXTRA;
    wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpszClassName=class_name;
    require(RegisterClassW(&wc)!=0,"Cannot register hidden control host.");
    auto project=authored(1280,680); // 720 lines with room for the taskbar.
    require(project==authored(956,658),"Compact controls changed the project.");
    auto north=from_empty(1280,680);
    require(north==from_empty(956,658),"Compact controls changed the from-scratch roster.");
    std::cout<<"Native RTS controls PASS. Built a fresh roster and edited Dust Meridian on two layouts.\n";
    for(int i=1; i<argc; ++i) {
        const auto& sample=i==1 ? project : north;
        fs::path file(argv[i]);
        require(file.extension()==L".syd" && !fs::exists(file),"Provide a new .syd file.");
        Project restored;
        std::string error;
        if (!save_project(sample,file,error) || !load_project(file,restored,error) || !validate(restored,error))
            throw std::runtime_error(error);
        require(sample==restored,"Saved RTS project changed on reload.");
        std::cout<<"Saved and reloaded "<<sample.title<<".\n";
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr<<"RTS editor test failed: "<<error.what()<<'\n';
    return 1;
}
