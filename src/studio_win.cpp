#include "studio_win.hpp"
#include "ui_scale.hpp"
#include "menu_win.hpp"
#include "catalog_win.hpp"
#include "rts_player_win.hpp"
#include "content.hpp"
#include <windowsx.h>
#include <commdlg.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <functional>
#include <stdexcept>
#include <tuple>

namespace sy {
namespace studio {
namespace fs=std::filesystem;
using Color=COLORREF;
using W=std::wstring;
constexpr Color navy=RGB(12,21,27), low=RGB(19,31,39), slate=RGB(28,44,54), edge=RGB(49,71,81),
  active=RGB(26,74,73), teal=RGB(82,223,194), amber=RGB(248,194,108), ash=RGB(156,181,193),
  ink=RGB(237,243,246), bad=RGB(250,127,99);
W wide(std::string_view v){
    W s(MultiByteToWideChar(CP_UTF8,0,v.data(),int(v.size()),nullptr,0),0);
    if (!s.empty()) MultiByteToWideChar(CP_UTF8,0,v.data(),int(v.size()),s.data(),int(s.size()));return s;
}
std::string narrow(const W& v){
    std::string s(WideCharToMultiByte(CP_UTF8,0,v.data(),int(v.size()),nullptr,0,nullptr,nullptr),0);
    if(!s.empty()) WideCharToMultiByte(CP_UTF8,0,v.data(),int(v.size()),s.data(),int(s.size()),nullptr,nullptr);return s;
}
W num(int n){return std::to_wstring(n);}
RECT box(int x,int y,int w,int h){return {x,y,x+w,y+h};}
void fill(HDC dc,RECT r,Color c){SetDCBrushColor(dc,c);FillRect(dc,&r,HBRUSH(GetStockObject(DC_BRUSH)));}
void frame(HDC dc,RECT r,Color c){SetDCBrushColor(dc,c);FrameRect(dc,&r,HBRUSH(GetStockObject(DC_BRUSH)));}
struct Font {
    HFONT h;
    Font(int size,int weight=FW_NORMAL,const wchar_t* face=L"Segoe UI"){
        h=CreateFontW(-size,0,0,0,weight,0,0,0,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,
            ANTIALIASED_QUALITY,DEFAULT_PITCH,face);
    }
    ~Font(){DeleteObject(h);}
};
struct Field {W name,value; std::vector<W> options;};
struct Form {
    W name;
    std::vector<Field> fields;
    Font font{16};
    static INT_PTR CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
        auto* self=reinterpret_cast<Form*>(GetWindowLongPtrW(w,DWLP_USER));
        if(msg==WM_INITDIALOG){
            self=reinterpret_cast<Form*>(lp);SetWindowLongPtrW(w,DWLP_USER,lp);
            SetWindowTextW(w,self->name.c_str());
            RECT area{};SystemParametersInfoW(SPI_GETWORKAREA,0,&area,0);
            const int spacing=std::clamp(int((area.bottom-area.top-112)/std::max(1,int(self->fields.size()))),32,43);
            int height=112+int(self->fields.size())*spacing;
            SetWindowPos(w,nullptr,(area.left+area.right-570)/2,(area.top+area.bottom-height)/2,570,height,SWP_NOZORDER);
            auto make=[&](int id, const wchar_t* cls,const W& name,DWORD flags,int x,int y,int width,int h){
                auto item=CreateWindowExW(0,cls,name.c_str(),WS_CHILD|WS_VISIBLE|flags,x,y,width,h,w,HMENU(INT_PTR(id)),nullptr,nullptr);
                SendMessageW(item,WM_SETFONT,WPARAM(self->font.h),FALSE);return item;
            };
            int y=15,i=0;
            for(auto& f:self->fields){
                make(0,L"STATIC",f.name,0,16,y+5,185,27);
                if(f.options.empty())make(200+i,L"EDIT",f.value,WS_BORDER|WS_TABSTOP|ES_AUTOHSCROLL,204,y,328,29);
                else{
                    auto combo=make(200+i,L"COMBOBOX",L"",WS_TABSTOP|WS_VSCROLL|CBS_DROPDOWNLIST,204,y,328,300);
                    for(auto& t:f.options) SendMessageW(combo,CB_ADDSTRING,0,LPARAM(t.c_str()));
                    SendMessageW(combo,CB_SETCURSEL,_wtoi(f.value.c_str()),0);
                }
                ++i;y+=spacing;
            }
            make(IDOK,L"BUTTON",L"Apply",WS_TABSTOP|BS_DEFPUSHBUTTON,298,y,112,33);
            make(IDCANCEL,L"BUTTON",L"Cancel",WS_TABSTOP,420,y,112,33);return TRUE;
        }
        if(!self)return FALSE;
        if(msg==WM_COMMAND && (LOWORD(wp)==IDOK || LOWORD(wp)==IDCANCEL)){
            if(LOWORD(wp)==IDOK){
                int i=200;
                for(auto& f:self->fields){
                    auto h=GetDlgItem(w,i++);
                    if(!f.options.empty())f.value=num(int(SendMessageW(h,CB_GETCURSEL,0,0)));
                    else{
                        W s(GetWindowTextLengthW(h)+1,0);
                        GetWindowTextW(h,s.data(),int(s.size()));s.resize(wcslen(s.c_str()));f.value=s;
                    }
                }
            }
            EndDialog(w,LOWORD(wp));return TRUE;
        }
        return FALSE;
    }
    bool run(HWND owner){
        struct alignas(DWORD) T {DLGTEMPLATE dlg{}; WORD a{},b{},c{};} t;
        t.dlg.style=WS_POPUP|WS_CAPTION|WS_SYSMENU|DS_MODALFRAME;
        return DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&t.dlg,owner,proc,LPARAM(this))==IDOK;
    }
    int val(int i) const {
        auto s=narrow(fields.at(i).value);int n{};
        auto result=std::from_chars(s.data(),s.data()+s.size(),n);
        if(result.ec!=std::errc{}||result.ptr!=s.data()+s.size())throw std::runtime_error("Enter whole numbers for numeric fields.");
        return n;
    }
    std::string text(int i) const{return narrow(fields.at(i).value);}
};
struct Panel {
    static constexpr int minWidth=960,minHeight=620;
    HWND hwnd{};
    HDC dc{};
    UiScale uiScale;
    int w{},h{};
    bool done{},tracking{},dragging{};
    int wheelDelta{};
    POINT mouse{-100,-100};
    Font tiny{14,FW_SEMIBOLD},regular{16},strong{17,FW_SEMIBOLD},title{28,FW_BOLD},hero{37,FW_BOLD},
         mono{15,FW_BOLD,L"Consolas"};
    struct Hit{RECT rc;int id;};
    std::vector<Hit> hits;
    virtual ~Panel()=default;
    virtual void paint()=0;
    virtual void click(int){}
    virtual void pointer(POINT,bool){}
    virtual void key(int code){if(code==VK_ESCAPE)close(false);}
    virtual void wheel(int){}
    virtual bool pan(int,int){return false;}
    virtual bool tick(){return false;}
    virtual bool hover(POINT){return false;}
    int hit(POINT at) const {
        auto target=std::ranges::find_if(hits,[&](const auto& h){return PtInRect(&h.rc,at);});
        return target==hits.end()?0:target->id;
    }
    void close(bool applied){done=applied;if(hwnd)DestroyWindow(hwnd);}
    void repaint(){if(hwnd)InvalidateRect(hwnd,nullptr,FALSE);}
    void resize(){
        RECT area{};GetClientRect(hwnd,&area);
        if(IsRectEmpty(&area))return;
        uiScale.resize(area.right,area.bottom,minWidth,minHeight);
        // Refresh the hover target even if the pointer stays still while zooming.
        POINT at{};
        if(GetCursorPos(&at)&&ScreenToClient(hwnd,&at))
            mouse=PtInRect(&area,at)||dragging?uiScale.logical(at):POINT{-100,-100};
        repaint();
    }
    void draw(HDC target,RECT bounds){
        hits.clear();w=bounds.right-bounds.left;h=bounds.bottom-bounds.top;
        int saved=SaveDC(target);SetViewportOrgEx(target,bounds.left,bounds.top,nullptr);
        dc=target;SetBkMode(dc,TRANSPARENT);fill(dc,box(0,0,w,h),navy);paint();RestoreDC(target,saved);
    }
    void text(int x,int y,int width,int height,const W& label,Font& font,Color c,UINT align=DT_LEFT){
        RECT rc=box(x,y,width,height);SetTextColor(dc,c);auto old=SelectObject(dc,font.h);
        DrawTextW(dc,label.c_str(),int(label.size()),&rc,DT_NOPREFIX|align|((align&DT_WORDBREAK)?0:DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS));
        SelectObject(dc,old);
    }
    void button(int id,RECT rc,const W& label,bool primary=false){
        hits.push_back({rc,id}); bool hovered=PtInRect(&rc,mouse);
        fill(dc,rc,primary?(hovered?RGB(125,240,215):teal):hovered?active:slate);frame(dc,rc,primary||hovered?teal:edge);
        text(rc.left+3,rc.top,rc.right-rc.left-6,rc.bottom-rc.top,label,tiny,primary?navy:ink,DT_CENTER);
    }
    void warning(const W& value){MessageBoxW(hwnd,value.c_str(),L"Switchyard Studio",MB_OK|MB_ICONWARNING);}
    static LRESULT CALLBACK proc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
        auto* self=reinterpret_cast<Panel*>(GetWindowLongPtrW(w,GWLP_USERDATA));
        if(msg==WM_NCCREATE){
            self=static_cast<Panel*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(w,GWLP_USERDATA,LONG_PTR(self));self->hwnd=w;
        }
        if(!self)return DefWindowProcW(w,msg,wp,lp);
        auto pointer_position=[&]{
            POINT at{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            if(msg==WM_MOUSEWHEEL)ScreenToClient(w,&at);
            return self->uiScale.logical(at);
        };
        try{
            switch(msg){
            case WM_ERASEBKGND:return 1;
            case WM_CLOSE:self->key(VK_ESCAPE);return 0;
            case WM_GETMINMAXINFO:{
                auto outer=box(0,0,minWidth,minHeight);
                AdjustWindowRectEx(&outer,WS_OVERLAPPEDWINDOW,FALSE,0);
                reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize={
                    std::max(980L,outer.right-outer.left),std::max(680L,outer.bottom-outer.top)};
                return 0;
            }
            case WM_SIZE:if(wp!=SIZE_MINIMIZED)self->resize();return 0;
            case WM_TIMER:if(self->tick())self->repaint();return 0;
            case WM_MBUTTONDOWN:
                self->mouse=pointer_position();
                if(self->pan(0,0)){SetCapture(w);self->dragging=true;SetCursor(LoadCursorW(nullptr,IDC_SIZEALL));}
                return 0;
            case WM_MBUTTONUP:if(GetCapture()==w)ReleaseCapture();return 0;
            case WM_CAPTURECHANGED:self->dragging=false;return 0;
            case WM_MOUSELEAVE:
                self->tracking=false;self->mouse={-100,-100};self->hover(self->mouse);self->repaint();return 0;
            case WM_MOUSEMOVE:{
                if(!self->tracking){
                    TRACKMOUSEEVENT watch{sizeof watch,TME_LEAVE,w,0};
                    self->tracking=TrackMouseEvent(&watch)!=FALSE;
                }
                const auto old=self->mouse,pt=pointer_position();self->mouse=pt;
                if(self->dragging){
                    self->pan(pt.x-old.x,pt.y-old.y);self->repaint();SetCursor(LoadCursorW(nullptr,IDC_SIZEALL));
                }else{
                    int now=self->hit(pt);
                    if(self->hover(pt)||self->hit(old)!=now)self->repaint();
                    if(now)SetCursor(LoadCursorW(nullptr,IDC_HAND));
                }
                return 0;
            }
            case WM_MOUSEWHEEL:{
                self->mouse=pointer_position();
                self->wheelDelta+=GET_WHEEL_DELTA_WPARAM(wp);
                if(int steps=self->wheelDelta/WHEEL_DELTA){self->wheelDelta%=WHEEL_DELTA;self->wheel(steps);self->repaint();}
                return 0;
            }
            case WM_KEYDOWN:
                if(!(lp&(1L<<30))||(wp>=VK_LEFT&&wp<=VK_DOWN)){
                    if(self->uiScale.key(wp)){self->resize();UpdateWindow(w);}
                    else{self->key(int(wp));self->repaint();}
                }
                return 0;
            case WM_LBUTTONDOWN:case WM_RBUTTONDOWN:{
                const auto pt=pointer_position();self->mouse=pt;
                if(int id=self->hit(pt)){
                    if(msg==WM_LBUTTONDOWN)self->click(id);
                }
                else self->pointer(pt,msg==WM_RBUTTONDOWN);
                self->repaint();return 0;
            }
            case WM_PAINT:{
                PAINTSTRUCT ps{}; auto target=BeginPaint(w,&ps);
                auto& ui=self->uiScale;
                const auto area=box(0,0,ui.width,ui.height);
                auto mem=CreateCompatibleDC(target);auto bitmap=CreateCompatibleBitmap(target,area.right,area.bottom);
                auto old=SelectObject(mem,bitmap);
                if(bitmap){self->draw(mem,area);ui.present(target,mem);}
                SelectObject(mem,old);DeleteObject(bitmap);DeleteDC(mem);EndPaint(w,&ps);return 0;
            }
            }
        }catch(const std::exception& ex){self->warning(wide(ex.what()));return 0;}
        return DefWindowProcW(w,msg,wp,lp);
    }
    bool run(HWND owner,const W& heading){
        auto inst=GetModuleHandleW(nullptr);WNDCLASSW cls{};cls.hInstance=inst;cls.lpfnWndProc=proc;
        cls.lpszClassName=L"Switchyard.ProjectWorkspace";cls.style=CS_HREDRAW|CS_VREDRAW;
        cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);RegisterClassW(&cls);
        MONITORINFO monitor{sizeof monitor};GetMonitorInfoW(MonitorFromWindow(owner,MONITOR_DEFAULTTONEAREST),&monitor);
        auto area=monitor.rcWork;
        const int width=std::min(uiScale.initial(1480),int(area.right-area.left));
        const int height=std::min(uiScale.initial(946),int(area.bottom-area.top));
        HWND win=CreateWindowExW(0,cls.lpszClassName,heading.c_str(),WS_OVERLAPPEDWINDOW,
            (area.left+area.right-width)/2,(area.top+area.bottom-height)/2,width,height,owner,nullptr,inst,this);
        if(!win)return false;
        if(owner)EnableWindow(owner,FALSE);
        ShowWindow(win,SW_SHOW);
        MSG msg{};
        while(IsWindow(win)){
            auto v=GetMessageW(&msg,nullptr,0,0);
            if(v<=0){if(v==0)PostQuitMessage(int(msg.wParam));break;}
            TranslateMessage(&msg);DispatchMessageW(&msg);
        }
        if(owner&&IsWindow(owner)){EnableWindow(owner,TRUE);SetActiveWindow(owner);}
        hwnd=nullptr;return done;
    }
};
} // namespace studio
std::optional<std::string> ask_address(HWND owner){
    studio::Form form{L"Direct match",{{L"Private IPv4 address",L"127.0.0.1"}}};
    if(form.run(owner))return form.text(0);return {};
}
bool edit_objective(HWND owner,const Project& map,rts::Definition& def) {
    using namespace studio;
    auto& g=def.goal;
    std::vector<W> types{L"Any"}; int target=0;
    for(auto& t:def.types){types.push_back(wide(t.name));if(g.type==t.id)target=int(types.size())-1;}
    Form form{L"Victory conditions",{{L"Alternate victory",num(g.kind),{L"Headquarters only",L"Hold zone for ticks",L"Deliver ore credits",L"Evacuate units",L"Survive for ticks",L"Destroy all of type"}},
        {L"Center X",num(g.center.x)},{L"Center Y",num(g.center.y)},{L"Radius in cells",num(g.radius)},
        {L"Amount or ticks",num(g.amount)},{L"Deadline ticks (0 off)",num(g.deadline)},{L"Evacuate or destroy",num(target),types}}};
    while(form.run(owner))try{
        auto draft=def;
        int choice=form.val(6);
        draft.goal={form.val(0),{form.val(1),form.val(2)},form.val(3),form.val(4),form.val(5),choice?def.types.at(choice-1).id:0};
        if(!draft.goal.kind)draft.goal={};
        std::string error;
        if(!rts::validate(map,draft,error))throw std::runtime_error(error);
        g=draft.goal;return true;
    }catch(const std::exception& e){MessageBoxW(owner,wide(e.what()).c_str(),L"Objective",MB_OK|MB_ICONWARNING);}
    return false;
}
namespace studio {
// The simulation owns the outcome of an order. Keep its previous snapshot on
// screen while the recorded steps play, including targets removed at arrival.
struct Playback {
    using Clock=std::chrono::steady_clock;
    std::optional<realm::Session> before;
    realm::TravelTrace routes;
    Clock::time_point started{};
    int length{};
    double progress{},seconds{};
    void begin(const realm::Session& game) {
        before.emplace(game);routes.clear();length=0;progress=0.;
    }
    void start() {
        for(auto& path:routes)if(!path.empty())length=std::max(length,path.back().step);
        if(!length){clear();return;}
        // Readable on short walks. Cross-map orders gradually accelerate.
        seconds=std::min(6.0,std::min(12,length)*.145+std::max(0,length-12)*.064);
        started=Clock::now();
    }
    bool advance(Clock::time_point now) {
        if(!before)return false;
        progress=length*std::clamp(std::chrono::duration<double>(now-started).count()/seconds,0.,1.);
        return progress<length;
    }
    void clear(){before.reset();routes.clear();progress=0;length=0;}
    struct Pose{Cell from,to;double t;int heading,frame;};
    Pose pose(int i,const realm::Piece& piece) const {
        Pose result{piece.cell,piece.cell,0,piece.heading,0};
        if(i>=int(routes.size())||routes[i].empty())return result;
        const auto& route=routes[i];
        auto next=std::upper_bound(route.begin(),route.end(),progress,
            [](double time,const realm::TravelStep& sample){return time<sample.step;});
        if(next==route.end()){
            result.from=result.to=route.back().cell;
            return result;
        }
        if(next!=route.begin())result.from=std::prev(next)->cell;
        result.to=next->cell;
        result.t=std::clamp(progress+1-next->step,0.,1.);
        const int dx=result.to.x-result.from.x,dy=result.to.y-result.from.y;
        if(dx||dy)result.heading=int(std::round(std::atan2(double(dy),double(dx))*4./3.141592653589793))&7;
        result.frame=int(progress*10);
        return result;
    }
};
// Match the inset geometry in WorldView so no scene artwork obscures it.
RECT inset(RECT board){
    const int width=board.right-board.left,height=board.bottom-board.top;
    if(width<500||height<340)return {};
    const int w=std::clamp(width/6,114,208),h=w/2+8;
    return box(board.left+12,board.bottom-12-h,w,h);
}
void clip_board(HDC dc,RECT board){
    IntersectClipRect(dc,board.left,board.top,board.right,board.bottom);
    RECT mini=inset(board);
    if(mini.right)ExcludeClipRect(dc,mini.left-2,mini.top-2,mini.right+2,mini.bottom+2);
}
void draw_diamond(HDC dc,POINT c,int d,Color accent) {
    POINT shape[]={{c.x-2*d,c.y},{c.x,c.y-d},{c.x+2*d,c.y},{c.x,c.y+d},{c.x-2*d,c.y}};
    for(auto [color,size]:{std::pair{navy,4},std::pair{accent,2}}){
        auto pen=CreatePen(PS_SOLID,size,color);auto previous=SelectObject(dc,pen);
        Polyline(dc,shape,5);SelectObject(dc,previous);DeleteObject(pen);
    }
}
void draw_path(HDC dc,RECT board,const Project& p,const WorldView& view,const Camera& cam,
               std::span<const Cell> steps,Color color) {
    const int saved=SaveDC(dc);clip_board(dc,board);
    int d=std::clamp(int(view.pitch(board,p,cam)/5),2,4);
    for(auto c:steps){
        POINT pos=view.cell_center(board,p,cam,c);
        if(!PtInRect(&board,pos))continue;
        fill(dc,box(pos.x-d-1,pos.y-d-1,d*2+3,d*2+3),navy);
        fill(dc,box(pos.x-d,pos.y-d,d*2+1,d*2+1),color);
    }
    RestoreDC(dc,saved);
}
void render_scene(HDC dc,RECT board,const Project& p,const realm::Scene& scene,const WorldView& view,
                  const Camera& camera,int selected,bool markers,const Playback* playback,bool live){
    const int saved=SaveDC(dc);
    clip_board(dc,board);
    struct Sprite{int i;POINT screen;Playback::Pose pose;};
    std::vector<Sprite> order;
    const int d=std::max(1,int(view.pitch(board,p,camera)));
    const auto mini=inset(board);
    const bool animate=playback && playback->before;
    for(int i=0;i<int(scene.pieces.size());++i){
        const auto& piece=scene.pieces[i];if(piece.hp<(live?1:0)||!p.contains(piece.cell))continue;
        auto pose=animate?playback->pose(i,piece):Playback::Pose{piece.cell,piece.cell,0,piece.heading,0};
        auto c=view.cell_center(board,p,camera,pose.from);
        if(pose.t>0){
            auto end=view.cell_center(board,p,camera,pose.to);
            c.x+=std::lround((end.x-c.x)*pose.t);
            c.y+=std::lround((end.y-c.y)*pose.t);
        }
        if(c.x<board.left-6*d||c.x>board.right+6*d||c.y<board.top-3*d||c.y>board.bottom+9*d)continue;
        order.push_back({i,c,pose});
    }
    std::ranges::sort(order,[](const Sprite& a,const Sprite& b){return a.screen.y==b.screen.y?a.i<b.i:a.screen.y<b.screen.y;});
    for(auto [i,c,pose]:order){
        const auto& a=scene.pieces[i];const auto& k=scene.kinds[a.kind];
        auto accent=k.role==realm::foe?bad:i==selected?teal:amber;
        if(i==selected)draw_diamond(dc,c,d,teal);
        int scale=k.role==realm::hall?int(d*3.1):k.role==realm::relic?int(d*1.7):int(d*2.45);
        art::draw_model(dc,k.model,k.role==realm::foe?1:0,pose.heading,c.x,c.y,scale,pose.frame);
        if(markers&&d>6&&(k.role<=realm::foe||k.role==realm::relic||k.role==realm::resident||k.role==realm::exit_gate)){
            int top=c.y-d*(k.role==realm::relic?2:k.role==realm::exit_gate?6:4);
            if(k.role<=realm::foe){
                fill(dc,box(c.x-d,top,2*d,6),navy);
                fill(dc,box(c.x-d+1,top+1,(2*d-2)*(a.hp?a.hp:k.hp)/k.hp,4),k.role==realm::foe?bad:teal);
            }else{
                POINT pts[]={{c.x,top-6},{c.x+5,top},{c.x,top+6},{c.x-5,top}};
                auto brush=SelectObject(dc,GetStockObject(DC_BRUSH));SetDCBrushColor(dc,accent);
                Polygon(dc,pts,4);SelectObject(dc,brush);
            }
        }
    }
    RestoreDC(dc,saved);
    if(!markers||!mini.right)return;
    const double scale=double(mini.right-mini.left-16)/std::max(1,p.width+p.height);
    for(int i=0;i<int(scene.pieces.size());++i){
        auto& a=scene.pieces[i];if(a.hp<(live?1:0))continue;
        int role=scene.kinds[a.kind].role;
        if(role==realm::obstacle)continue;
        double x=a.cell.x-(p.width-1)*.5,y=a.cell.y-(p.height-1)*.5;
        if(animate){
            auto pose=playback->pose(i,a);
            x+=pose.from.x-a.cell.x+(pose.to.x-pose.from.x)*pose.t;
            y+=pose.from.y-a.cell.y+(pose.to.y-pose.from.y)*pose.t;
        }
        const int cx=(mini.left+mini.right)/2+int(std::round((x-y)*scale));
        const int cy=(mini.top+mini.bottom)/2+int(std::round((x+y)*scale*.5));
        const int sz=i==selected?3:1;
        const auto color=role==realm::foe?bad:role<=realm::companion||role==realm::hall?teal:
            role>=realm::home&&role<=realm::market?ash:amber;
        fill(dc,box(cx-sz-1,cy-sz-1,2*sz+3,2*sz+3),navy);
        fill(dc,box(cx-sz,cy-sz,2*sz+1,2*sz+1),color);
    }
}
} // namespace studio
void draw_scene(HDC dc,RECT board,const Project& p,const realm::Scene& scene,const WorldView& view,const Camera& camera,int selected,bool markers){
    studio::render_scene(dc,board,p,scene,view,camera,selected,markers,nullptr,false);
}

namespace studio {
struct Story : Panel {
    const Project& p;
    const realm::Scene& initial;
    realm::Scene draft;
    int selected{},first{},pick{},rows{1};
    RECT area{};
    WorldView view;
    Camera cam{};
    bool centered{};
    Story(const Project& map,const SceneLook& look,const realm::Scene& scene)
        :p(map),initial(scene),draft(scene){view.set_look(&look);}
    int count()const{return int(draft.rules.size());}
    W cell(Cell c) const{return num(c.x)+L", "+num(c.y);}
    W event(const realm::Rule& r) const{
        W what=wide(realm::trigger_name(r.event));
        if(r.event!=realm::on_turn && r.event!=realm::on_start){
            if(r.kind>=0&&r.kind<int(draft.kinds.size()))what+=L"   /   "+wide(draft.kinds[r.kind].name);
            if(r.cell.x>=0)what+=L"   ·   "+cell(r.cell);
        }
        return what;
    }
    W test(const realm::Rule& r) const{
        static constexpr const wchar_t* op[]={L"",L" = ",L" ≠ ",L" < ",L" ≥ "};
        return r.compare?L"V"+num(r.variable)+op[r.compare]+num(r.value):L"Always";
    }
    W effect(const realm::Rule& r) const{
        using namespace realm;
        W what=wide(effect_name(r.action));
        if(r.action==set_var||r.action==add_var)what=L"V"+num(r.variable)+(r.action==set_var?L" = ":L" += ")+num(r.argument);
        if(r.action==add_budget)what+=L" "+num(r.argument);
        if(r.action==remove_at)what=L"Remove   ·   "+cell(r.target);
        return what;
    }
    void reveal(int pos){
        selected=std::clamp(pos,0,std::max(0,count()-1));
        first=std::clamp(first,std::max(0,selected-rows+1),selected);
        centered=false;pick=0;
    }
    void paint() override {
        using namespace realm;
        const int split=w*56/100;
        fill(dc,box(0,0,w,78),low);fill(dc,box(24,21,6,34),teal);
        text(47,11,split-60,36,L"Story rules",title,ink);
        text(48,46,split-64,21,wide(p.title)+L"     /     "+num(count())+L" RULES",tiny,ash);
        button(2,box(w-398,19,120,39),L"Objective");
        button(3,box(w-266,19,117,39),L"+ Add rule");
        button(1,box(w-133,19,109,39),L"Apply",true);
        text(26,91,split-48,20,L"INITIAL OBJECTIVE",tiny,teal);
        text(26,113,w-55,29,draft.goal.empty()?L"Use the level default":wide(draft.goal),strong,ink);
        const int step=63;
        rows=std::max(1,(h-281)/step);
        first=std::clamp(first,0,std::max(0,count()-rows));
        text(31,156,47,21,L"NO.",tiny,ash);
        text(80,156,split/2-78,21,L"EVENT",tiny,ash);
        text(split/2,156,split/5,21,L"CONDITION",tiny,ash);
        text(split*7/10,156,split/4,21,L"ACTION",tiny,ash);
        for(int j=0;j<rows && j+first<count();++j){
            auto i=first+j;auto& r=draft.rules[i];int y=183+j*step;
            RECT rc=box(24,y,split-44,step-5);
            hits.push_back({rc,100+i});fill(dc,rc,i==selected?active:low);
            if(i==selected)fill(dc,box(24,y,4,step-5),teal);
            text(33,y,42,step-5,(i<9?L"0":L"")+num(i+1),mono,i==selected?teal:ash);
            text(80,y+4,split/2-89,25,event(r),strong,ink);
            text(split/2,y+4,split/5-6,25,test(r),mono,amber);
            text(split*7/10,y+4,split*3/10-27,25,effect(r),strong,teal);
            text(80,y+29,split-107,23,(r.once?L"Once":L"Repeat")+W(L"      ")+wide(r.text),tiny,ash);
        }
        if(!count())text(30,206,split-54,80,L"Add a rule to connect an event to an action. Rules run from top to bottom.",regular,ash,DT_WORDBREAK);
        const int x=split+8,ww=w-x-24;
        area=box(x,158,ww,h-421);
        auto rule=count()?draft.rules[selected]:Rule{};
        if(!centered){
            cam={};while(cam.zoom<225&&view.pitch(area,p,cam)<16)cam.zoom+=15;
            Cell c=rule.action==remove_at?rule.target:rule.cell;
            if(!p.contains(c)){
                auto found=std::ranges::find(draft.pieces,rule.kind,&Piece::kind);
                c=found!=draft.pieces.end()?found->cell:draft.pieces.empty()?Cell{p.width/2,p.height/2}:draft.pieces.front().cell;
            }
            view.center_cell(area,p,cam,c);centered=true;
        }
        Snapshot empty;
        view.draw(dc,area,p,&empty,cam,{},0,false,false);
        draw_scene(dc,area,p,draft,view,cam,-1,false);
        if(rule.cell.x>=0)view.draw_brush_outline(dc,area,p,cam,rule.cell,rule.cell,true);
        if(rule.action==remove_at)view.draw_brush_outline(dc,area,p,cam,rule.target,rule.target,true,true);
        frame(dc,area,edge);
        if(count()){
            text(x,h-248,ww,27,L"RULE   "+num(selected+1)+L"   /   "+(rule.once?L"ONCE":L"REPEATABLE"),tiny,amber);
            text(x,h-217,ww,32,event(rule)+L"    →    "+effect(rule),strong,ink);
            text(x,h-177,ww,65,rule.text.empty()?L"No message":wide(rule.text),regular,ash,DT_WORDBREAK);
            int slot=(split-69)/6;
            constexpr const wchar_t* labels[]={L"Edit",L"Duplicate",L"Earlier",L"Later",L"Delete",L"Any cell"};
            for(int i=0;i<6;++i)button(i+4,box(24+i*(slot+5),h-93,slot,38),labels[i],i==0);
            button(10,box(x,h-93,ww/3-5,38),L"Pick event cell",pick==1);
            button(11,box(x+ww/3,h-93,ww/3-5,38),L"Pick removal",pick==2);
            button(12,box(x+ww*2/3,h-93,ww/3,38),L"Fit map");
        }
        fill(dc,box(0,h-42,w,42),low);
        text(23,h-41,w-46,40,pick?L"Click a map cell to bind it. Esc cancels the pick.":
            L"↑ ↓   Select rule      /      Enter   Edit      /      Wheel   Scroll list or zoom map      /      Esc   Cancel",tiny,ash);
    }
    void wheel(int n)override{
        if(PtInRect(&area,mouse))view.zoom_at(area,p,cam,mouse,n);
        else first=std::clamp(first-n,0,std::max(0,count()-rows));
    }
    void pointer(POINT point,bool)override{
        if(!PtInRect(&area,point))return;
        if(view.center_from_map(area,p,cam,point))return;
        auto c=view.pick(area,p,cam,point);if(!c||!pick||!count())return;
        auto& r=draft.rules[selected];
        if(pick==1)r.cell=*c;
        else{r.target=*c;r.action=realm::remove_at;}
        pick=0;
    }
    void key(int k)override{
        if(k==VK_ESCAPE){
            if(pick){pick=0;return;}
            if(draft==initial||MessageBoxW(hwnd,L"Discard rule edits?",L"Story rules",MB_YESNO)==IDYES)close(false);
        }
        if(k==VK_UP||k==VK_DOWN)reveal(selected+(k==VK_UP?-1:1));
        if(k==VK_RETURN)click(count()?4:3);
    }
    void click(int id)override{
        using namespace realm;
        if(id>=100){reveal(id-100);return;}
        if(id==1){close(true);return;}
        if(id==2){
            Form f{L"Initial objective",{{L"Text (blank for default)",wide(draft.goal)}}};
            if(f.run(hwnd)){
                auto value=f.text(0);if(!value.empty()&&!valid_project_title(value)){warning(L"Use a single line of up to 128 UTF-8 bytes.");return;}
                draft.goal=value;
            }
            return;
        }
        if((id==3||id==5)&&count()>=max_rules){warning(L"Use at most 256 rules.");return;}
        if(!count()&&id!=3)return;
        if(id==3||id==4){
            auto r=id==4?draft.rules[selected]:Rule{};
            std::vector<W> kinds{L"Any type"},events,checks,effects,variables;
            for(auto& k:draft.kinds)kinds.push_back(wide(k.name));
            for(int i=0;i<=on_clear;i++)events.push_back(wide(trigger_name(i)));
            for(int i=0;i<=at_least;i++)checks.push_back(wide(compare_name(i)));
            for(int i=0;i<=add_budget;i++)effects.push_back(wide(effect_name(i)));
            for(int i=0;i<variable_count;i++)variables.push_back(L"V"+num(i)+(i<first_campaign_variable?L"   /   This level":L"   /   Campaign"));
            Form f{L"Story rule",{{L"Event",num(r.event),events},{L"Object type",num(r.kind+1),kinds},
                {L"Event X (-1 for any)",num(r.cell.x)},{L"Event Y (-1 for any)",num(r.cell.y)},
                {L"Variable",num(r.variable),variables},{L"Condition",num(r.compare),checks},{L"Compare with",num(r.value)},
                {L"Action",num(r.action),effects},{L"Set or add amount",num(r.argument)},
                {L"Removal X",num(r.target.x)},{L"Removal Y",num(r.target.y)},
                {L"Frequency",num(int(r.once)),{L"Every time",L"Once per level"}},
                {L"Message or objective",wide(r.text)}}};
            if(!f.run(hwnd))return;
            r={f.val(0),{f.val(2),f.val(3)},f.val(1)-1,f.val(4),f.val(5),f.val(6),f.val(7),f.val(8),{f.val(9),f.val(10)},f.val(11)!=0,f.text(12)};
            if((r.cell!=Cell{-1,-1}&&!p.contains(r.cell))||(r.action==remove_at&&!p.contains(r.target))){
                warning(L"Use a valid map cell. Set both event coordinates to -1 to accept any cell.");return;}
            if(r.value < -1000000||r.value>1000000||r.argument < -1000000||r.argument>1000000||
               ((!r.text.empty()||r.action==set_objective)&&!valid_project_title(r.text))){
                warning(L"Use values within ±1,000,000 and text up to 128 UTF-8 bytes. Set objective requires text.");return;}
            if(id==3){draft.rules.push_back(r);reveal(count()-1);}else{draft.rules[selected]=r;reveal(selected);}
        }else if(id==5){
            auto copy=draft.rules[selected];draft.rules.insert(draft.rules.begin()+selected+1,copy);reveal(selected+1);
        }else if(id==6||id==7){
            int to=selected+(id==6?-1:1);
            if(to>=0&&to<count()){std::swap(draft.rules[selected],draft.rules[to]);reveal(to);}
        }else if(id==8){
            if(MessageBoxW(hwnd,L"Remove this rule?",L"Story rules",MB_YESNO)==IDYES){
                draft.rules.erase(draft.rules.begin()+selected);reveal(selected);}
        }else if(id==9){draft.rules[selected].cell={-1,-1};pick=0;}
        else if(id==10||id==11)pick=pick==id-9?0:id-9;
        else if(id==12)view.fit_map(area,p,cam);
    }
};
struct Level : Panel {
    Project& p;
    realm::Session game;
    WorldView view;
    const SceneLook& style;
    Camera camera{};
    bool edit{},centered{};
    int choice{},page{},rotation{};
    RECT board{};
    std::vector<realm::Scene> history;
    Level(Project& map,const SceneLook& look,bool editing,const realm::CampaignMemory* memory=nullptr):p(map),game(p,memory),style(look),edit(editing){
        view.set_look(&look);
        if(game.scene.mode==realm::settlement&&!edit){
            auto first=std::ranges::find_if(game.scene.kinds,[](const auto& k){
                return k.role>=realm::home&&k.role<=realm::market;
            });
            if(first!=game.scene.kinds.end())choice=int(first-game.scene.kinds.begin());
        }
        if(edit){game.scene=*p.scene;game.message="Select a type and place it on the map. Right-click removes an object.";}
    }
    void remember(){
        if(history.size()>=50)history.erase(history.begin());
        history.push_back(game.scene);
    }
    void undo(){
        if(history.empty())return;
        game.scene=std::move(history.back());history.pop_back();
        choice=std::min(choice,int(game.scene.kinds.size())-1);page=0;
    }
    void reset_view(){
        camera={};auto& pieces=game.scene.pieces;
        while(camera.zoom<230&&view.pitch(board,p,camera)<20)camera.zoom+=10;
        Cell c=pieces.empty()?Cell{p.width/2,p.height/2}:pieces[std::min(game.active,int(pieces.size())-1)].cell;
        view.center_cell(board,p,camera,{std::min(p.width-1,c.x+(game.scene.mode==realm::settlement?1:4)),c.y});
        centered=true;
    }
    struct Action {Cell cell{};int building{-1};bool endTurn{};};
    struct Hint {
        std::optional<Cell> cell;
        W label;
        Color tint{teal};
        std::vector<Cell> route;
    } hint;
    Playback playback;
    std::optional<Action> queued;
    std::vector<int> shortcuts;
    int partyFirst{};
    bool exiting{},rejected{};
    const realm::Session& displayed()const{return playback.before?*playback.before:game;}
    bool turns_enabled()const{
        const auto& s=game.scene;
        return !edit&&(s.mode==realm::tactics||s.mode==realm::settlement||
            std::ranges::any_of(s.rules,[](const auto& rule){return rule.event==realm::on_turn;}));
    }
    std::vector<int> allies(const realm::Session& current) const{
        std::vector<int> list;
        for(int i=0;i<int(current.scene.pieces.size());++i)
            if(current.scene.pieces[i].hp>0&&current.type(i).role<=realm::companion)list.push_back(i);
        return list;
    }
    // The diamond under a sprite's head often belongs to the row behind it.
    // Prefer an occupied ground pivot, then the frontmost visible silhouette.
    std::optional<Cell> target(POINT pt)const{
        if(!PtInRect(&board,pt))return {};
        const auto mini=inset(board);
        if(PtInRect(&mini,pt))return {};
        auto picked=view.pick(board,p,camera,pt);
        if(edit||playback.before||(picked&&game.at(*picked)>=0)||GetKeyState(VK_SHIFT)<0)return picked;
        const int pitch=std::max(1,int(view.pitch(board,p,camera)));
        int depth=INT_MIN;
        for(int i=0;i<int(game.scene.pieces.size());++i){
            const auto& item=game.scene.pieces[i];if(item.hp<=0)continue;
            const auto role=game.type(i).role;
            const auto at=view.cell_center(board,p,camera,item.cell);
            const int height=at.y-pt.y;
            if(at.y<depth||height<0||height>pitch*7)continue;
            int tall=role<=realm::foe||role==realm::resident?4:role==realm::relic?2:role==realm::exit_gate?6:3;
            int radius=role<=realm::resident?pitch:pitch*3/2;
            if(std::abs(pt.x-at.x)<=radius&&height<=pitch*tall){
                depth=at.y;picked=item.cell;
            }
        }
        return picked;
    }
    void preview(){
        using namespace realm;
        hint={};
        if(exiting||playback.before||(!edit&&game.result))return;
        hint.cell=target(mouse);if(!hint.cell)return;
        const auto c=*hint.cell;
        const auto& s=game.scene;
        auto warn=[&](W msg){hint.label=std::move(msg);hint.tint=bad;};
        auto pos=num(c.x)+L", "+num(c.y);
        if(edit){
            auto found=std::ranges::find(s.pieces,c,&Piece::cell);
            if(found!=s.pieces.end())hint.label=wide(s.kinds[found->kind].name)+L"    /    "+pos;
            else if(p.terrain[p.index(c)].tile==Tile::water)warn(L"Water    /    "+pos);
            else hint.label=L"Place "+wide(s.kinds[choice].name)+L"    /    "+pos;
            return;
        }
        int i=game.at(c);
        if(s.mode==settlement){
            if(i>=0){
                auto& k=game.type(i);
                hint.label=wide(k.name);
                if(k.role>=home&&k.role<=market)hint.label+=L"    /    Right-click to reclaim "+num(k.cost/2);
                return;
            }
            const auto& k=s.kinds[choice];
            if(k.role<home||k.role>market)warn(L"Select a building");
            else if(p.terrain[p.index(c)].tile==Tile::water)warn(L"Requires dry land");
            else if(s.budget<k.cost)warn(L"Need "+num(k.cost-s.budget)+L" more coins");
            else if(s.pieces.size()>=4096)warn(L"No sites left");
            else if(!std::ranges::any_of(s.pieces,[&](const auto& a){
                int r=s.kinds[a.kind].role;
                return a.hp>0&&r>=hall&&r<=market&&std::abs(c.x-a.cell.x)+std::abs(c.y-a.cell.y)<=5;
            }))warn(L"Build within 5 cells of town");
            else hint.label=L"Build "+wide(k.name)+L"    /    "+num(k.cost)+L" coins";
            return;
        }
        const auto& actor=s.pieces[game.active];
        const int r=i<0?-1:game.type(i).role;
        W what=i>=0?wide(game.type(i).name):L"Move";
        if(r==leader||r==companion){hint.label=L"Select "+what;return;}
        if(r==obstacle&&s.mode!=custom&&s.rules.empty()){warn(what+L"    /    Blocked");return;}
        const int range=r==foe?game.type(game.active).range:i>=0?1:0;
        const auto distance=[c](Cell a){return std::abs(c.x-a.x)+std::abs(c.y-a.y);};
        if(distance(actor.cell)>range){
            auto steps=game.path(actor.cell,c,i>=0);
            if(steps.empty()){warn(L"No path");return;}
            for(auto step:steps){
                hint.route.push_back(step);
                if(distance(step)<=range)break;
            }
        }
        int cost=int(hint.route.size())+(r==foe?2:0);
        if(r==foe)what=L"Attack "+what+L"  "+num(s.pieces[i].hp)+L" HP";
        else if(r==resident)what=L"Speak to "+what;
        else if(r==relic)what=L"Collect "+what;
        if(s.mode==tactics){
            const int left=6-actor.spent;
            if(cost>left){
                hint.route.resize(std::min(size_t(left),hint.route.size()));
                if(hint.route.empty()){warn(L"Need "+num(cost)+L" AP    /    End turn");return;}
                hint.tint=amber;
                hint.label=L"Move "+num(int(hint.route.size()))+L" cells    /    Continue next turn";
            }else hint.label=what+L"    /    "+num(cost)+L" AP";
        }else hint.label=what+(hint.route.empty()?W{}:L"    /    "+num(int(hint.route.size()))+L" steps");
    }
    bool hover(POINT point)override{
        auto at=target(point);
        if(at&&!exiting&&!game.result)SetCursor(LoadCursorW(nullptr,IDC_CROSS));
        return !playback.before&&at!=hint.cell;
    }
    bool pan(int dx,int dy)override{
        if(exiting||(!dragging&&!PtInRect(&board,mouse)))return false;
        camera.pan_x+=dx;camera.pan_y+=dy;return true;
    }
    void act(Action command,bool animate){
        if(playback.before){queued=command;return;}
        if(game.result||edit)return;
        const bool travel=animate&&game.scene.mode!=realm::settlement;
        if(travel)playback.begin(game);
        auto trace=travel?&playback.routes:nullptr;
        rejected=false;
        if(command.endTurn)game.end_turn(trace);
        else rejected=!game.interact(command.cell,command.building,trace);
        if(travel){
            playback.start();
            if(playback.before&&hwnd&&!SetTimer(hwnd,1,16,nullptr))playback.clear();
        }
    }
    void finish_animation(){
        if(hwnd)KillTimer(hwnd,1);
        playback.clear();
        auto command=queued;queued.reset();
        if(command&&!game.result)act(*command,true);
    }
    bool tick()override{
        if(!playback.before)return false;
        if(!playback.advance(Playback::Clock::now()))finish_animation();
        return true;
    }
    void feedback(RECT area,const W& label,POINT anchor,Color tint){
        if(label.empty())return;
        auto font=SelectObject(dc,tiny.h);
        SIZE size{};GetTextExtentPoint32W(dc,label.c_str(),int(label.size()),&size);SelectObject(dc,font);
        const int width=std::min(int(area.right-area.left)-24,int(size.cx)+32);
        int x=std::clamp(int(anchor.x)-width/2,int(area.left+12),int(area.right-width-12));
        int y=anchor.y+26;
        if(y+35>area.bottom-5)y=anchor.y-66;
        if(y+35>inset(area).top&&x<inset(area).right+5)y=std::min(y,int(inset(area).top)-42);
        y=std::max(y,int(area.top)+6);
        auto r=box(x,y,width,32);
        fill(dc,r,navy);frame(dc,r,tint);
        text(x+6,y,width-12,32,label,tiny,tint,DT_CENTER);
    }
    void canvas(const realm::Session& current){
        Snapshot backdrop;
        view.draw(dc,board,p,&backdrop,camera,{},0,false,false);
        preview();
        if(!hint.route.empty())draw_path(dc,board,p,view,camera,hint.route,hint.tint);
        if(playback.before){
            std::vector<Cell> path;
            for(auto& steps:playback.routes)for(auto& sample:steps)
                if(sample.step>playback.progress)path.push_back(sample.cell);
            draw_path(dc,board,p,view,camera,path,teal);
        }
        render_scene(dc,board,p,current.scene,view,camera,edit?-1:current.active,true,&playback,!edit);
        if(hint.cell){
            auto center=view.cell_center(board,p,camera,*hint.cell);
            const int saved=SaveDC(dc);clip_board(dc,board);
            draw_diamond(dc,center,std::max(2,int(view.pitch(board,p,camera))),hint.tint);
            RestoreDC(dc,saved);
            feedback(board,hint.label,center,hint.tint);
        }
        if(playback.before){
            int width=std::min(380L,board.right-40);
            int x=(board.right-width)/2;
            fill(dc,box(x,board.top+14,width,39),navy);
            text(x+13,board.top+14,width-104,35,queued?L"Next destination queued":L"Moving   /   "+num(int(playback.progress))+L" of "+num(playback.length),tiny,ink);
            button(18,box(x+width-96,board.top+18,91,27),L"Skip   Enter");
            fill(dc,box(x,board.top+50,int(width*playback.progress/playback.length),3),teal);
        }
    }
    void portrait(int model,int team,int heading,RECT rc,int size){
        const auto fit=art::fit_model(model,heading,rc,size);
        int saved=SaveDC(dc);IntersectClipRect(dc,rc.left,rc.top,rc.right,rc.bottom);
        art::draw_model(dc,model,team,heading,fit.x,fit.y,fit.half,0);
        RestoreDC(dc,saved);
    }
    void meter(int x,int y,int width,int current,int full,Color color,int height=5){
        fill(dc,box(x,y,width,height),edge);
        fill(dc,box(x,y,int(double(width)*std::clamp(current,0,std::max(0,full))/std::max(1,full)),height),color);
    }
    void party_panel(const realm::Session& current,int x,int ww,int bottom){
        const auto& s=current.scene;
        const auto& actor=s.pieces[current.active];
        const auto& k=current.type(current.active);
        const bool turns=s.mode==realm::tactics,tight=h<795;
        const int high=tight?90:134;
        const int avatar=tight?80:112;
        fill(dc,box(x,89,ww,high),slate);
        portrait(k.model,0,actor.heading,box(x+ww-avatar,92,avatar-6,high-8),88);
        text(x+12,94,ww-avatar-12,22,wide(realm::role(k.role)),tiny,teal);
        text(x+12,116,ww-avatar-8,tight?29:38,wide(k.name),tight?strong:title,ink);
        text(x+12,89+high-34,ww-avatar,26,num(std::max(0,actor.hp))+L" / "+num(k.hp)+L" HP",mono,ink);
        meter(x,89+high-4,ww,actor.hp,k.hp,actor.hp*3<k.hp?bad:teal,4);
        int y=high+102;
        if(turns){
            text(x,y,ww/2,26,L"AP   "+num(6-actor.spent)+L" / 6",strong,amber);
            text(x+ww/2,y,ww/2,26,L"Range   "+num(k.range),regular,ash,DT_RIGHT);
            for(int i=0;i<6;++i)fill(dc,box(x+i*ww/6,y+32,ww/6-4,8),i<6-actor.spent?amber:edge);
            text(x,y+44,ww,28,L"Damage  "+num(k.strength)+L"      /      Attack  2 AP",tiny,ash);
            y+=80;
        }else{
            text(x,y,ww,tight?44:64,wide(k.line),regular,ash,DT_WORDBREAK|DT_END_ELLIPSIS);
            y+=tight?47:69;
        }
        const auto list=allies(current);
        const int row=tight?47:58;
        const int rows=std::max(1,(bottom-y-36)/row);
        partyFirst=std::clamp(partyFirst,0,std::max(0,int(list.size())-rows));
        text(x,y,ww-86,27,L"PARTY    /    "+num(int(list.size())),tiny,ash);
        if(int(list.size())>rows){button(7,box(x+ww-82,y,38,27),L"‹");button(8,box(x+ww-39,y,39,27),L"›");}
        y+=34;
        for(int j=partyFirst;j<std::min(int(list.size()),partyFirst+rows);++j){
            int i=list[j];const auto& member=current.type(i);
            const auto& unit=s.pieces[i];
            auto r=box(x,y,ww,row-5);
            hits.push_back({r,1000+i});shortcuts.push_back(1000+i);
            const bool picked=i==current.active,over=PtInRect(&r,mouse);
            fill(dc,r,picked?active:over?slate:navy);frame(dc,r,picked||over?teal:edge);
            if(picked)fill(dc,box(x,y,4,row-5),teal);
            if(j-partyFirst<9)text(x+6,y,24,row-5,num(j-partyFirst+1),mono,picked?teal:ash,DT_CENTER);
            portrait(member.model,0,unit.heading,box(x+31,y+4,38,row-13),34);
            text(x+74,y+4,ww-148,row-21,wide(member.name),strong,ink);
            text(x+ww-83,y+4,ww>260?69:74,row-21,turns?num(6-unit.spent)+L" AP":num(unit.hp)+L" HP",mono,turns?amber:ash,DT_RIGHT);
            meter(x+74,y+row-17,ww-87,unit.hp,member.hp,unit.hp*3<member.hp?bad:teal,3);
            y+=row;
        }
        if(y+38<bottom){
            text(x,y,ww,32,list.size()>1?L"Tab   Next ally      /      H   Center":L"H   Center on player",tiny,ash);
            y+=39;
        }
        // These contacts are also marked on the minimap. Looking at one
        // never issues an order, moves an actor or consumes an action.
        if(bottom-y>=86&&!playback.before){
            std::vector<std::pair<int,int>> contacts;
            for(int i=0;i<int(s.pieces.size());++i){
                const auto& item=s.pieces[i];int role=current.type(i).role;
                if(item.hp<=0||role<realm::foe||role>realm::exit_gate||(turns&&role!=realm::foe))continue;
                int distance=std::abs(item.cell.x-actor.cell.x)+std::abs(item.cell.y-actor.cell.y);
                contacts.emplace_back(distance,i);
            }
            std::ranges::sort(contacts);
            if(!contacts.empty())text(x,y,ww,28,turns?L"ENEMIES    /    CLICK TO LOCATE":L"NEARBY    /    CLICK TO LOCATE",tiny,ash);
            y+=33;
            for(auto [distance,i]:contacts){
                if(y+48>bottom)break;
                const auto& targetKind=current.type(i);
                const auto& item=s.pieces[i];
                const bool hostile=targetKind.role==realm::foe;
                RECT rc=box(x,y,ww,46);bool over=PtInRect(&rc,mouse);
                hits.push_back({rc,6000+i});
                fill(dc,rc,over?slate:navy);frame(dc,rc,over?teal:edge);
                portrait(targetKind.model,hostile?1:0,item.heading,box(x+5,y+3,44,40),30);
                text(x+54,y+3,ww-144,20,wide(targetKind.name),regular,ink);
                text(x+54,y+23,ww-65,19,hostile?num(item.hp)+L" HP    /    Range "+num(targetKind.range):
                     wide(realm::role(targetKind.role)),tiny,hostile?bad:amber);
                text(x+ww-93,y+3,ww>260?79:84,21,num(distance)+(distance==1?L" cell":L" cells"),tiny,ash,DT_RIGHT);
                y+=51;
            }
        }
    }
    void objects_panel(const realm::Session& current,int x,int ww,int bottom) {
        using namespace realm;
        const auto& s=current.scene;
        int y=88;
        const bool tight=h<780;
        if(!edit){
            text(x,y,ww,25,L"MONTHLY INCOME",tiny,ash);
            text(x,y+24,ww,35,L"+ "+num(current.income)+L" coins",title,amber);
            y+=67;
            const int slot=(ww-12)/3;
            for(auto [n,label,value]:{std::tuple{0,L"Homes",current.beds},std::tuple{1,L"Food",current.food},std::tuple{2,L"Capacity",current.available}}){
                auto rc=box(x+n*(slot+6),y,slot,55);fill(dc,rc,slate);
                text(rc.left,y+4,slot,20,label,tiny,ash,DT_CENTER);
                text(rc.left,y+23,slot,26,num(value),strong,value<=current.population?amber:ink,DT_CENTER);
            }
            y+=tight?68:78;
        }
        std::vector<int> list;
        for(int i=0;i<int(s.kinds.size());++i)if(edit||(s.kinds[i].role>=home&&s.kinds[i].role<=market))list.push_back(i);
        int room=bottom-y-35-(edit?0:tight?37:55);
        const int row=edit?58:std::clamp(room/std::max(1,int(list.size())),44,64);
        const int rows=std::max(1,room/row);
        page=std::clamp(page,0,std::max(0,int(list.size())-rows));
        text(x,y,ww-80,26,edit?L"LEVEL OBJECTS":L"CONSTRUCTION",tiny,ash);
        if(int(list.size())>rows){button(7,box(x+ww-81,y,37,26),L"‹");button(8,box(x+ww-39,y,39,26),L"›");}
        y+=35;
        int detail=choice;
        for(int j=page;j<std::min(int(list.size()),page+rows);++j){
            int i=list[j];const auto& k=s.kinds[i];
            auto rc=box(x,y,ww,row-5);
            bool over=PtInRect(&rc,mouse);
            if(over)detail=i;
            hits.push_back({rc,100+i});shortcuts.push_back(100+i);
            fill(dc,rc,choice==i?active:over?slate:navy);frame(dc,rc,choice==i||over?teal:edge);
            if(choice==i)fill(dc,box(x,y,4,row-5),teal);
            if(!edit&&j-page<9)text(x+6,y,21,row-5,num(j-page+1),mono,choice==i?teal:ash,DT_CENTER);
            portrait(k.model,k.role==foe?1:0,0,box(x+(edit?5:27),y+3,edit?55:43,row-11),28);
            const int left=edit?65:77;
            text(x+left,y+1,ww-left-8,(row-5)/2,wide(k.name),strong,ink);
            W value=edit?wide(role(k.role)):num(k.cost)+L" coins";
            text(x+left,y+(row-5)/2,ww-left-8,(row-5)/2,value,tiny,!edit&&k.cost>s.budget?bad:choice==i?teal:ash);
            y+=row;
        }
        if(!edit){
            W help=wide(s.kinds[detail].line);
            if(list.empty())help=L"No buildable types in this town.";
            text(x,y+3,ww,std::min(58,std::max(0,bottom-y-4)),help,regular,ash,DT_WORDBREAK|DT_END_ELLIPSIS);
            if(bottom-y>=133){
                const int forecast=std::min(current.available,current.population+4);
                text(x,bottom-75,ww,22,L"NEXT MONTH",tiny,ash);
                text(x,bottom-52,ww,23,num(forecast)+L" residents     /     "+
                     num(std::min(1000000,s.budget+current.income))+L" coins",strong,ink);
                meter(x,bottom-17,ww,forecast,s.target,forecast>current.population?teal:amber);
            }
            return;
        }
        y=h-230;
        button(10,box(x,y,ww/2-4,34),L"Properties");
        button(11,box(x+ww/2+4,y,ww/2-4,34),L"Choose model");
        button(12,box(x,y+41,ww/2-4,34),L"+ Type");
        button(13,box(x+ww/2+4,y+41,ww/2-4,34),L"Level settings");
        button(14,box(x,y+82,ww/2-4,34),L"Undo");
        button(15,box(x+ww/2+4,y+82,ww/2-4,34),L"Rotate   "+num(rotation*45)+L"°");
        button(16,box(x,y+123,ww,34),L"Story rules    /    "+num(int(s.rules.size())),true);
    }
    void paint() override {
        using namespace realm;
        const auto& current=displayed();
        const auto& s=current.scene;
        const bool city=s.mode==settlement,turns=s.mode==tactics,freeform=s.mode==custom;
        const int sw=std::clamp(w/4,287,340),bar=72,footer=70;
        board={0,bar,w-sw,h-footer};
        if(!centered)reset_view();
        canvas(current);
        const int x=board.right+16,ww=sw-32;
        fill(dc,box(board.right,bar,sw,h-bar),low);
        fill(dc,box(board.right,bar,1,h-bar),edge);
        fill(dc,box(0,bar-1,w,1),edge);
        fill(dc,box(0,0,6,bar-1),teal);
        const int titleWidth=board.right-283;
        text(23,6,titleWidth,35,wide(p.title),title,ink);
        text(24,40,titleWidth,24,edit?L"LEVEL DESIGN    /    "+wide(name(s.mode)):wide(current.objective()),regular,teal);
        auto stat=[&](int left,const W& label,const W& value,Color color){
            fill(dc,box(left-11,14,1,43),edge);
            text(left,11,112,19,label,tiny,ash);text(left,31,112,28,value,strong,color);
        };
        if(edit){
            stat(board.right-240,L"OBJECTS",num(int(s.pieces.size())),ink);
            stat(board.right-116,L"MAP",num(p.width)+L" × "+num(p.height),ink);
        }else{
            stat(board.right-240,city?L"TREASURY":turns?L"DEFEATED":L"COINS",num(turns?current.kills:s.budget),amber);
            stat(board.right-116,city?L"MONTH":turns||turns_enabled()?L"TURN":freeform?L"FOUND":L"RELICS",
                city||turns?num(current.turn)+L" / "+num(s.limit):turns_enabled()?num(current.turn):
                freeform?num(current.score):num(current.score)+L" / "+num(s.target),ink);
            if(city)meter(0,bar-4,board.right,current.population,s.target,teal,4);
        }
        button(5,box(x,17,70,37),L"Fit   F");
        button(6,box(x+77,17,84,37),L"Home   H");
        button(1,box(x+168,17,ww-168,37),edit?L"Apply":L"Leave",edit);
        int bottom=edit?h-237:turns_enabled()?h-134:h-footer-10;
        shortcuts.clear();
        if(!edit&&!city)party_panel(current,x,ww,bottom);
        else objects_panel(current,x,ww,bottom);
        if(turns_enabled()){
            if(!playback.before)button(4,box(x,h-124,ww,42),city?L"Next month    ·    Space":L"End turn    ·    Space",true);
            else text(x,h-124,ww,42,L"Resolving turn…",regular,ash,DT_CENTER);
        }
        fill(dc,box(0,h-footer,w,footer),navy);
        fill(dc,box(0,h-footer,w,1),edge);
        text(20,h-64,w-40,30,playback.before?L"Following the route. Click to queue the next destination.":wide(current.message),strong,rejected?bad:ink);
        text(20,h-36,w-40,27,edit?L"Click to place    /    Right-click to erase    /    Wheel zooms    /    Middle drag pans    /    Esc cancels":
            city?L"Select a building and click a site    /    Right-click to demolish    /    Wheel zooms    /    Middle drag pans":
            turns?L"Click to move or attack    /    Movement costs 1 AP per cell    /    Firing costs 2 AP    /    Space ends the turn":
            L"Click to move or interact    /    Middle drag pans    /    Wheel zooms    /    H centers    /    Esc opens the menu",tiny,ash);
        if(!edit&&(current.result||exiting)){
            hits.clear();
            int l=(w-470)/2,t=(h-203)/2;
            fill(dc,box(l-4,t-4,478,211),navy);
            fill(dc,box(l,t,470,203),low);frame(dc,box(l,t,470,203),edge);
            fill(dc,box(l,t,470,4),current.result<0?bad:teal);
            text(l+24,t+14,422,51,exiting?L"Leave this level?":current.result==1?L"Chapter complete":L"Chapter lost",hero,ink);
            text(l+25,t+72,420,51,exiting?L"Leaving discards your progress in this level.":wide(p.title),regular,ash,DT_WORDBREAK);
            if(exiting){
                button(17,box(l+24,t+137,198,43),L"Resume    Esc",true);
                button(19,box(l+238,t+137,208,43),L"Leave level");
            }else button(1,box(l+24,t+137,422,43),L"Continue    Enter",true);
        }
    }

    void key(int code) override {
        if(code==VK_ESCAPE){
            if(edit){
                if(game.scene!=*p.scene&&MessageBoxW(hwnd,L"Discard level edits?",L"Level designer",MB_YESNO)!=IDYES)return;
                close(false);
            }else if(playback.before){queued.reset();finish_animation();}
            else if(game.result)close(true);
            else exiting=!exiting;
            return;
        }
        if(exiting){if(code==VK_RETURN)exiting=false;return;}
        if(code==VK_RETURN&&playback.before){finish_animation();return;}
        if(!edit&&game.result){if(code==VK_RETURN)close(true);return;}
        if(code==VK_SPACE&&turns_enabled()&&!playback.before)click(4);
        else if(code=='H'||code==VK_HOME)reset_view();
        else if(code=='F')click(5);
        else if(code>='1'&&code<='9'&&code-'1'<int(shortcuts.size())&&!playback.before)click(shortcuts[code-'1']);
        else if(code==VK_TAB&&!edit&&game.scene.mode!=realm::settlement&&!playback.before){
            auto list=allies(game);
            if(list.empty())return;
            auto i=std::ranges::find(list,game.active);
            auto index=(int(i-list.begin())+1)%int(list.size());
            click(1000+list[index]);
            partyFirst=index;
        }
        else if(code=='Z'&&edit&&GetKeyState(VK_CONTROL)<0)undo();
        else if(code==VK_LEFT)camera.pan_x+=65;
        else if(code==VK_RIGHT)camera.pan_x-=65;
        else if(code==VK_UP)camera.pan_y+=48;
        else if(code==VK_DOWN)camera.pan_y-=48;
    }
    void wheel(int amount)override{
        if(exiting||(!edit&&game.result))return;
        if(PtInRect(&board,mouse))view.zoom_at(board,p,camera,mouse,amount);
        else if(!edit&&game.scene.mode!=realm::settlement)partyFirst-=amount;
        else page-=amount;
    }
    void click(int id) override {
        auto& s=game.scene;
        if(id==17){exiting=false;return;}
        if(id==19){close(false);return;}
        if(id==18){finish_animation();return;}
        if(id==1){
            if(edit){
                auto check=p;check.scene=s;std::string reason;
                if(!validate(check,reason)){warning(wide(reason));return;}
                p.scene=s;
            }else if(!game.result){
                if(playback.before){queued.reset();finish_animation();}
                exiting=true;return;
            }
            close(true);return;
        }
        if(exiting||(!edit&&game.result))return;
        if(id==4&&turns_enabled()&&!playback.before){act({{},-1,true},hwnd!=nullptr);return;}
        if(id==5){view.fit_map(board,p,camera);return;}
        if(id==6){reset_view();return;}
        if(id==7||id==8){
            (edit||s.mode==realm::settlement?page:partyFirst)+=id==7?-1:1;
            return;
        }
        if(id>=6000){
            const int index=id-6000;
            if(index>=int(s.pieces.size())||s.pieces[index].hp<=0||playback.before)return;
            view.center_cell(board,p,camera,s.pieces[index].cell);
            game.message=game.type(index).name+" centered. Press H to return to your party.";rejected=false;
            return;
        }
        if(id>=1000){
            const int index=id-1000;
            if(index>=int(s.pieces.size())||s.pieces[index].hp<=0||playback.before)return;
            game.active=index;view.center_cell(board,p,camera,s.pieces[index].cell);
            game.message=game.type(index).name+" selected.";rejected=false;return;
        }
        if(id>=100){if(id-100<int(s.kinds.size()))choice=id-100;return;}
        if(!edit)return;
        if(id==14){undo();return;}
        if(id==16){
            Story story(p,style,s);
            if(story.run(hwnd,L"Story rules") && story.draft!=s){remember();s=std::move(story.draft);}
            return;
        }
        if(id==15){rotation=(rotation+1)%8;return;}
        if(id==11){
            int model=select_model(hwnd,s.kinds.at(choice).model);
            if(model>0){remember();s.kinds[choice].model=model;}
            return;
        }
        if(id==13){
            Form form{L"Level settings",{{L"Goal count",num(s.target)},{L"Starting coins",num(s.budget)},{L"Turn or month limit",num(s.limit)}}};
            if(form.run(hwnd)){
                auto target=form.val(0),budget=form.val(1),limit=form.val(2);
                remember();s.target=target;s.budget=budget;s.limit=limit;
            }
            return;
        }
        if(id!=10&&id!=12)return;
        auto k=s.kinds.at(choice);
        if(id==12){if(s.kinds.size()>=256)return;k.name="New type";}
        std::vector<W> roles;
        for(int i=0;i<=realm::spring;i++)roles.push_back(wide(realm::role(i)));
        Form f{L"Object properties",{{L"Name",wide(k.name)},{L"Role",num(k.role),roles},{L"Health",num(k.hp)},
              {L"Damage or output",num(k.strength)},{L"Cost or reward",num(k.cost)},{L"Attack range",num(k.range)},
              {L"Dialogue or detail",wide(k.line)}}};
        if(!f.run(hwnd))return;
        k.name=f.text(0);k.role=f.val(1);k.hp=f.val(2);k.strength=f.val(3);k.cost=f.val(4);k.range=f.val(5);k.line=f.text(6);
        if(!valid_project_title(k.name)||(!k.line.empty()&&!valid_project_title(k.line))||
            k.hp<1||k.hp>10000||k.strength<1||k.strength>1000||k.cost<0||k.cost>100000||k.range<1||k.range>64){
            warning(L"Check name and dialogue (128 bytes), health (1–10000), output (1–1000), cost (0–100000) and range (1–64).");
            return;
        }
        remember();
        if(id==12){choice=int(s.kinds.size());s.kinds.push_back(k);page=choice;}
        else s.kinds[choice]=k;
    }
    void pointer(POINT point,bool erase) override {
        if(!PtInRect(&board,point)||exiting||(!edit&&game.result))return;
        if(view.center_from_map(board,p,camera,point))return;
        auto c=target(point);if(!c)return;
        auto& s=game.scene;
        if(!edit){
            act({*c,erase?-2:choice,false},hwnd!=nullptr);
        }else{
            auto found=std::ranges::find(s.pieces,*c,&realm::Piece::cell);
            if(erase){if(found!=s.pieces.end()){remember();s.pieces.erase(found);}return;}
            if(found!=s.pieces.end()){choice=found->kind;page=choice;return;}
            if(s.pieces.size()>=4096||p.terrain[p.index(*c)].tile==Tile::water)return;
            remember();s.pieces.push_back({choice,*c,0,rotation});
        }
    }
};
} // namespace studio
bool edit_scene(HWND owner,Project& map,const SceneLook& look){
    studio::Level panel(map,look,true);return panel.run(owner,L"Level designer");
}
std::optional<bool> play_scene(HWND owner,const Project& p,const SceneLook& look,realm::CampaignMemory* memory){
    auto copy=p;
    studio::Level panel(copy,look,false,memory);
    panel.run(owner,studio::wide(p.title));
    panel.game.commit(memory);
    if(panel.game.result)return panel.game.result==1;
    return {};
}
void story_preview(HDC dc,RECT extent,const Project& p,const SceneLook& look,int selected){
    studio::Story panel(p,look,*p.scene);
    panel.selected=std::clamp(selected,0,std::max(0,panel.count()-1));panel.draw(dc,extent);
}
void scene_preview(HDC dc,RECT extent,const Project& p,const SceneLook& look,realm::Session& session,int choice,bool editing){
    auto copy=p;
    studio::Level panel(copy,look,editing);
    if(!editing){
        panel.game.scene=session.scene;panel.game.message=session.message;panel.game.turn=session.turn;
        panel.game.goal=session.goal;panel.game.variables=session.variables;
        panel.game.score=session.score;panel.game.kills=session.kills;panel.game.result=session.result;panel.game.active=session.active;panel.game.population=session.population;
        panel.game.census();
    }
    panel.choice=choice;panel.draw(dc,extent);
}
namespace studio {
struct Hub : Panel {
    Campaign& game;
    fs::path& file;
    fs::path mapfile,result;
    CampaignExport exporter{};
    CampaignPlaytest playtest{};
    int level{},first{},templ{4};
    std::vector<W> genres;
    CampaignProject asset;
    WorldView view;
    Camera camera{};
    W message;
    bool loaded{},preview{};
    Hub(Campaign& c,fs::path& path):game(c),file(path){loaded=!file.empty()&&!c.missions.empty();}
    void refresh(){
        preview=false;
        if(!loaded)return;
        genres.clear();
        for(auto& m:game.missions){
            Project p;std::string why;
            if(load_project(campaign_path(file.parent_path(),m.project),p,why))
                genres.push_back(p.scene?wide(realm::name(p.scene->mode)):p.skirmish?L"Real-time strategy":L"Tactical mission");
            else genres.push_back(L"Missing map");
        }
        level=std::clamp(level,0,int(game.missions.size())-1);
        std::string error;
        if(!load_campaign_project(game,file.parent_path(),game.missions[level].id,asset,error))message=wide(error);
        else preview=true;
    }
    void cover(RECT rect){
        auto& p=asset.project;
        auto& look=asset.look;
        camera={};
        view.set_look(&look);
        while(camera.zoom<220&&view.pitch(rect,p,camera)<16)camera.zoom+=10;
        Cell pos=p.skirmish&&!p.skirmish->starts.empty()?p.skirmish->starts.front().cell:
            p.scene&&!p.scene->pieces.empty()?p.scene->pieces.front().cell:Cell{p.width/2,p.height/2};
        pos.x=std::min(p.width-1,pos.x+3);
        view.center_cell(rect,p,camera,pos);
        Snapshot none;
        view.draw(dc,rect,p,p.scene||p.skirmish?&none:nullptr,camera,{},0,false,false);
        if(p.skirmish) draw_rts_overlay(dc,rect,p,*p.skirmish,view,camera);
        if(p.scene)draw_scene(dc,rect,p,*p.scene,view,camera);
    }
    void paint() override {
        fill(dc,box(0,0,w,72),low);fill(dc,box(0,71,w,1),edge);
        fill(dc,box(23,22,6,27),teal);fill(dc,box(32,15,6,27),amber);
        text(51,11,304,45,L"Switchyard",title,ink);text(216,18,199,35,L"/    GAME STUDIO",tiny,ash);
        button(2,box(w-342,19,107,34),L"New game");
        button(3,box(w-225,19,119,34),L"Open game");
        button(1,box(w-96,19,74,34),L"Canvas");
        if(!loaded){
            int x=w>=1300?416:333;
            text(28,92,x-47,44,L"Create a game",title,ink);
            text(29,137,x-46,50,L"Choose a complete project to adapt.",regular,ash,DT_WORDBREAK);
            const int step=std::min(79,(h-290)/6);
            int row=185;
            for(int i=0;i<6;i++){
                RECT r=box(24,row,x-42,step-7);hits.push_back({r,100+i});fill(dc,r,i==templ?active:low);
                if(i==templ)fill(dc,box(24,row,4,step-7),teal);
                text(42,row+(step<57?12:4),x-80,24,wide(book::modes[i]),strong,i==templ?teal:ink);
                if(step>=57)text(42,row+28,x-75,20,wide(book::titles[i])+L"    /    "+num(i==4?5:i==0?4:3)+L" levels",tiny,ash);
                row+=step;
            }
            button(4,box(24,h-104,x-178,45),L"Create project",true);
            button(22,box(x-143,h-104,125,45),L"Start blank");
            int mode=templ==4?2:templ==5?realm::custom:templ;
            auto stage=book::level(mode,0);
            asset.project=std::move(stage.project);asset.look=stage.look;
            cover({x,92,w-24,h-173});
            text(x,h-161,w-x-34,42,wide(book::titles[templ]),title,ink);
            constexpr const wchar_t* hint[]={L"Build a base, mine ore and command land, air and naval forces through four operations.",
                L"Create a party, write dialogue, hide relics and lead explorers through three regions.",
                L"Design a working town. Balance housing, income and food across three development charters.",
                L"Lead a squad through three turn-based encounters. Spend actions on movement and ranged attacks.",
                L"Take one game from a relic hunt to a settlement, then into turn-based combat and two real-time battles.",
                L"Write your own rules. Connect clues, keys, switches and locations to build a puzzle without combat."};
            text(x,h-115,w-x-42,63,hint[templ],regular,ash,DT_WORDBREAK);
        }else{
            int x=w>=1300?366:302,ww=w-x-25;
            text(27,87,w-420,47,wide(game.title),hero,ink);
            text(29,137,w-360,21,num(int(game.missions.size()))+L" LEVELS    /    "+(game.menu.empty()?W(L"DEFAULT MENU"):W(L"CUSTOM MENU")),mono,ash);
            button(10,box(w-337,104,145,40),L"Play game");
            button(11,box(w-179,104,154,40),L"Export game",true);
            int row=184,step=63;int visible=std::max(1,(h-342)/step);
            first=std::clamp(first,0,std::max(0,int(game.missions.size())-visible));
            for(int i=first;i<std::min(int(game.missions.size()),first+visible);++i){
                auto& m=game.missions[i];auto rc=box(24,row,x-40,step-5);
                hits.push_back({rc,100+i});fill(dc,rc,i==level?active:low);frame(dc,rc,i==level?teal:edge);
                W prefix=i<9?L"0"+num(i+1):num(i+1);
                text(38,row+8,33,38,prefix,mono,i==level?teal:ash);
                text(79,row+4,x-115,25,wide(m.title),strong,ink);
                text(79,row+29,x-116,22,genres[i]+(m.id==game.entry?L"   ·   Entry":L""),tiny,i==level?teal:ash);
                row+=step;
            }
            button(20,box(25,h-153,42,33),L"↑");button(21,box(74,h-153,42,33),L"↓");
            button(5,box(126,h-153,x-143,33),L"+ Add level");
            button(6,box(25,h-110,x-42,40),L"Story and branches");
            if(preview){
                cover({x,183,w-25,h-272});
                auto& m=game.missions[level];auto& p=asset.project;
                W genre=p.scene?wide(realm::name(p.scene->mode)):p.skirmish?L"Real-time strategy":L"Tactical mission";
                text(x,h-260,ww,32,genre+L"   /   "+num(p.width)+L" × "+num(p.height),strong,teal);
                text(x,h-222,ww,58,wide(m.briefing),regular,ink,DT_WORDBREAK);
                auto dest=[&](const std::string& id)->W{const auto* next=campaign_mission(game,id);return next?wide(next->title):L"End";};
                text(x,h-165,ww,24,L"Win    →    "+dest(m.on_win)+L"           Loss    →    "+dest(m.on_loss),tiny,amber);
            }
            int part=(ww-36)/4;
            button(7,box(x,h-110,part,40),L"Title menu");
            button(8,box(x+part+12,h-110,part,40),L"Share roster");
            button(9,box(x+(part+12)*2,h-110,part,40),L"Test level");
            button(12,box(x+(part+12)*3,h-110,part,40),L"Edit level",true);
        }
        fill(dc,box(0,h-43,w,43),low);
        text(24,h-41,w-48,39,message.empty()?(loaded?L"↑ ↓   Select     /     Enter   Open     /     F5   Test level     /     Esc   Canvas":L"↑ ↓   Select template     /     Enter   Create project     /     Esc   Canvas"):message,tiny,ash);
    }
    void wheel(int delta)override{first-=delta;}
    void key(int code)override{
        if(code==VK_ESCAPE){close(false);return;}
        if(code==VK_F5 && loaded)click(9);
        if(code==VK_RETURN)click(loaded?12:4);
        if(code==VK_UP||code==VK_DOWN){
            int nextIndex=(loaded?level:templ)+(code==VK_UP?-1:1);
            nextIndex=std::clamp(nextIndex,0,loaded?int(game.missions.size())-1:5);
            if(loaded)first=std::clamp(first,nextIndex-std::max(1,(h-342)/63)+1,nextIndex);
            click(100+nextIndex);
        }
    }
    void click(int id)override{
        std::string error;
        if(id==1){close(false);return;}
        if(id>=100){
            message.clear();
            if(loaded){level=id-100;refresh();}else templ=id-100;
            return;
        }
        if(id==2){loaded=false;message.clear();return;}
        if(id==3||id==4||id==22){
            const int mode=id==22?6:templ;
            int width=64,height=48;
            if(id==22){
                Form size{L"Blank project",{{L"Width (6–256)",L"64"},{L"Height (6–256)",L"48"}}};
                if(!size.run(hwnd))return;
                width=size.val(0);height=size.val(1);
            }
            wchar_t path[4096]{};
            OPENFILENAMEW dlg{sizeof dlg};
            dlg.hwndOwner=hwnd;dlg.lpstrFile=path;dlg.nMaxFile=4096;
            dlg.Flags=OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST;
            dlg.lpstrFilter=L"Game projects\0*.sycampaign\0\0";
            dlg.lpstrTitle=L"Open a game project";
            if(id!=3){
                wcscpy_s(path,wide(book::titles[mode]).c_str());
                dlg.lpstrFilter=L"New project folder\0*.*\0\0";
                dlg.lpstrTitle=L"Name your new game folder";
                dlg.Flags|=OFN_NOTESTFILECREATE;
                if(!GetSaveFileNameW(&dlg))return;
            }else{
                dlg.Flags|=OFN_FILEMUSTEXIST;
                if(!GetOpenFileNameW(&dlg))return;
            }
            fs::path source=path;
            if(id!=3){
                if(!book::create(source,mode,narrow(source.filename().wstring()),error,width,height)){warning(wide(error));return;}
                source/="game.sycampaign";
            }
            Campaign newGame;
            if(!load_campaign(source,newGame,error)){warning(wide(error));return;}
            game=std::move(newGame);file=source;level=first=0;loaded=true;message=file.wstring();refresh();return;
        }
        if(!loaded)return;
        switch(id){
        case 20:--first;break;
        case 21:++first;break;
        case 5:{
            Form form{L"Add level",{{L"Level type",L"0",{L"Base building",L"Adventure",L"Settlement",L"Turn-based tactics",L"Custom rules",L"Blank custom level"}}}};
            if(!form.run(hwnd))break;
            int width=64,height=48;
            if(form.val(0)==5){
                Form size{L"Blank level",{{L"Width (6–256)",L"64"},{L"Height (6–256)",L"48"}}};
                if(!size.run(hwnd))break;
                width=size.val(0);height=size.val(1);
            }
            if(book::append(game,file,form.val(0),error,width,height)){
                level=int(game.missions.size())-1;first=level;message=L"Level added. Edit its briefing and links in Story and branches.";refresh();
            }
            break;
        }
        case 6:
            edit_campaign(hwnd,game,file,mapfile,exporter,playtest);
            loaded=!file.empty()&&!game.missions.empty();level=first=0;refresh();break;
        case 7:{
            MenuDocument menu=default_menu(game.title);
            auto target=game.menu.empty()?file.parent_path()/"title.symenu":campaign_path(file.parent_path(),game.menu);
            if(!game.menu.empty()&&!load_menu(target,menu,error))break;
            CampaignProject entry;
            const bool ok=load_campaign_project(game,file.parent_path(),game.entry,entry,error);
            if(!ok)break;
            if(edit_menu(hwnd,menu,target,&entry.project,&entry.look)){
                if(game.menu.empty()){game.menu="title.symenu";save_campaign(game,file,error);}
                message=L"Updated the title menu.";refresh();
            }
            break;
        }
        case 8:
            if(preview&&MessageBoxW(hwnd,L"Publish this level’s types to other levels of the same genre? Previous map files will be retained.",L"Shared roster",MB_YESNO|MB_ICONQUESTION)==IDYES)
                if(book::share(game,file,asset.project,error)){message=L"Roster synchronized. Earlier level files remain in the project folder.";refresh();}
            break;
        case 9:case 10:if(playtest)playtest(hwnd,game,file,id==9?game.missions[level].id:std::string{},error);break;
        case 11:if(exporter)exporter(hwnd,game,file,error);break;
        case 12:if(preview){result=asset.file;close(true);}break;
        }
        if(!error.empty())warning(wide(error));
    }
};
} // namespace studio

std::filesystem::path browse_game(HWND owner,Campaign& game,std::filesystem::path& file,const std::filesystem::path& opened,
                                 CampaignExport exporter,CampaignPlaytest playtest){
    studio::Hub ui(game,file);ui.mapfile=opened;ui.exporter=exporter;ui.playtest=playtest;
    if(ui.loaded)for(int i=0;i<int(game.missions.size());++i)
        if(campaign_path(file.parent_path(),game.missions[i].project)==opened)ui.first=ui.level=i;
    ui.refresh();ui.run(owner,L"Switchyard    /    Games");return ui.result;
}
void book_preview(HDC dc,RECT extent,const Campaign& source,const std::filesystem::path& file,int selected){
    auto c=source;auto path=file;studio::Hub hub(c,path);
    hub.level=selected;hub.refresh();hub.draw(dc,extent);
}
} // namespace sy
