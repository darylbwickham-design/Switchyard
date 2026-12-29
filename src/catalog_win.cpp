#include "catalog_win.hpp"
#include "landscape.hpp"
#include "rts_behaviors.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <vector>
#include <windowsx.h>

namespace sy {
namespace {
constexpr int columns=8, rows=4, page_size=columns*rows;
constexpr int starts[]{0,12,24,30,34,42,land::family_count};
constexpr const wchar_t* ground_names[]{L"Dirt",L"Grass",L"Road",L"Rail",L"Concrete",L"Water"};
constexpr const wchar_t* axis_names[]{L"Weapon",L"Support",L"Priority",L"Stance",L"Travel"};
constexpr const wchar_t* directions[]{L"E",L"SE",L"S",L"SW",L"W",L"NW",L"N",L"NE"};
constexpr COLORREF ink(unsigned c) { return RGB(c>>16,(c>>8)&255,c&255); }
constexpr auto bg=ink(0x101820),panel=ink(0x17232e),button=ink(0x20303c),hot=ink(0x2d4250),
    rule=ink(0x344552),dim=ink(0x8397a8),muted=ink(0xaac0cf),paper=ink(0xedf3f6),mint=ink(0x63e3cd),
    brass=ink(0xf7bf69),selected=ink(0x1d433f);
std::wstring wide(const std::string& value) {
    const int length=MultiByteToWideChar(CP_UTF8,0,value.data(),int(value.size()),nullptr,0);
    std::wstring out(length,L' ');
    if(length) MultiByteToWideChar(CP_UTF8,0,value.data(),int(value.size()),out.data(),length);
    return out;
}
std::wstring number(int n) { return std::to_wstring(n); }
std::wstring tag(int n) {
    auto digits=number(n);
    return std::wstring(4-std::min<std::size_t>(4,digits.size()),L'0')+digits;
}
HFONT font(int size,int weight=FW_NORMAL,const wchar_t* face=L"Segoe UI") {
    return CreateFontW(-size,0,0,0,weight,0,0,0,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY,DEFAULT_PITCH,face);
}
struct Fonts {
    HFONT heading=font(24,FW_SEMIBOLD),title=font(19,FW_SEMIBOLD),label=font(15,FW_SEMIBOLD),
          normal=font(14),small=font(13,FW_SEMIBOLD),code=font(13,FW_NORMAL,L"Consolas");
    ~Fonts() { for(auto f:{heading,title,label,normal,small,code}) DeleteObject(f); }
};
void fill(HDC dc,RECT r,COLORREF color) {
    SetDCBrushColor(dc,color);
    FillRect(dc,&r,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}
void border(HDC dc,RECT r,COLORREF color) {
    SetDCBrushColor(dc,color);
    FrameRect(dc,&r,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}
void line(HDC dc,int x,int y,int x2,int y2,COLORREF color) {
    SetDCPenColor(dc,color);
    MoveToEx(dc,x,y,nullptr); LineTo(dc,x2,y2);
}
void text(HDC dc,RECT r,const std::wstring& value,HFONT f,COLORREF color,UINT style=DT_LEFT) {
    SelectObject(dc,f); SetTextColor(dc,color);
    DrawTextW(dc,value.c_str(),int(value.size()),&r,style|DT_NOPREFIX|
              (style&DT_WORDBREAK ? 0:DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS));
}
RECT inset(RECT r,int x,int y) { InflateRect(&r,-x,-y);return r; }
enum class Item { none,automatic,reveal,cancel,apply,tab,group,thumb,page,turn,team,axis,reset };
struct Hit {
    Item kind{}; int value{}; RECT area{};
};
enum class Mode { terrain,model,loadout };

struct Catalog {
    Mode mode;
    rts::Type type;
    Fonts f;
    int chosen{},family{},page{},heading{},team{},axis{},motion{},wheel{};
    std::vector<Hit> hits;
    POINT cursor{-1,-1};
    DWORD input_time{};
    int input{-1};
    bool terrain() const { return mode==Mode::terrain; }
    bool behavior() const { return mode==Mode::loadout; }
    int per_family() const { return terrain() ? land::variants_per_family:art::models_per_family; }
    int count() const { return terrain() ? land::surface_count:art::model_count; }
    int minimum() const { return mode==Mode::model ? 1:0; }
    bool invalid_input() const { return input>=0 && (input<minimum() || input>count()); }
    int families() const { return count()/per_family(); }
    int pages() const { return per_family()/page_size; }
    int first() const { return family*per_family()+page*page_size+1; }
    int resolved() const { return chosen ? chosen:behavior() ? art::default_model(type):1; }
    int category() const {
        int i=0;
        while (i<5 && starts[i+1]<=family) ++i;
        return i;
    }
    bool enabled(int row) const {
        if (row>=3 && !mobile(type.role)) return false;
        if (row==0 || row==2 || row==3) return type.damage || type.range || type.cooldown;
        return true;
    }
    std::wstring name(int id) const {
        return wide(terrain() ? land::surface_name(id):art::model_name(id));
    }
    std::wstring family_name(int index) const {
        const auto id=index*per_family()+1;
        return wide(terrain() ? land::surface_family(id):art::model_family(id));
    }
    void choose(int id) {
        chosen=std::clamp(id,minimum(),count());
        const int index=resolved()-1;
        family=index/per_family();
        page=(index%per_family())/page_size;
    }
    Catalog(Mode kind,int id,const rts::Type* draft=nullptr):mode(kind) {
        if(draft) type=*draft;
        choose(id);
        if(behavior() && !enabled(0)) axis=1;
        hits.reserve(80);
    }
    Hit target(POINT p) const {
        for (auto hit:hits) if(PtInRect(&hit.area,p)) return hit;
        return {};
    }
    void control(HDC dc,RECT r,Item what,int value,const std::wstring& caption,bool active=false,HFONT face=nullptr) {
        hits.push_back({what,value,r});
        const auto over=PtInRect(&r,cursor);
        bool ok=what==Item::apply;
        fill(dc,r,ok ? over ? paper:mint : active ? selected:over ? hot:button);
        if(active) {
            fill(dc,{r.left,r.bottom-2,r.right,r.bottom},mint);
        }
        text(dc,inset(r,3,0),caption,face ? face:f.label,ok ? bg:active ? mint:over ? paper:muted,DT_CENTER);
    }
    // 32 consecutively numbered entries per page. Rows change kit, columns
    // change the object base. This remains true at every window size.
    void browse(HDC dc,int right,int h) {
        constexpr int x=20;
        int top=79;
        auto tabs=[&](int offset,int n,int line_count,bool category_row) {
            const auto across=(n+line_count-1)/line_count;
            for(int i=0;i<n;++i) {
                const auto index=i+offset, col=i%across, row=i/across;
                auto y=top+row*32;
                RECT r{x+(right-x)*col/across,y,x+(right-x)*(col+1)/across-3,y+29};
                auto caption=category_row ? ground_names[index]:family_name(index);
                control(dc,r,category_row ? Item::group:Item::tab,index,caption,
                        index==(category_row ? category():family),r.right-r.left<120 || caption.size()>14 ? f.small:f.label);
            }
            top+=32*line_count;
        };
        if(terrain()) {
            const auto c=category(), n=starts[c+1]-starts[c];
            tabs(0,6,1,true);
            top+=4;
            tabs(starts[c],n,n<=5 ? 1:2,false);
        } else tabs(0,families(),2,false);
        top+=6;
        text(dc,{x,top,right,top+24},family_name(family)+L"     /     "+number(per_family())+
             (terrain() ? L" variations":L" models"),f.label,paper);
        text(dc,{x,top,right-5,top+24},tag(first())+L"  -  "+tag(first()+page_size-1),f.code,dim,DT_RIGHT);
        top+=30;
        const int bottom=h-113;
        for(int i=0;i<page_size;++i) {
            const int id=first()+i,c=i%columns,row=i/columns;
            RECT r{x+(right-x)*c/columns,top+(bottom-top)*row/rows,
                   x+(right-x)*(c+1)/columns-4,top+(bottom-top)*(row+1)/rows-4};
            hits.push_back({Item::thumb,id,r});
            const bool current=id==resolved() && (chosen || behavior());
            const bool over=PtInRect(&r,cursor);
            fill(dc,r,current ? selected:over ? hot:panel);
            const int cx=(r.left+r.right)/2, width=r.right-r.left, height=r.bottom-r.top;
            auto saved=SaveDC(dc);
            IntersectClipRect(dc,r.left+1,r.top+1,r.right-1,r.bottom-1);
            if(terrain()) land::draw_sample(dc,id,cx,r.top+(height-18)/2,std::min(width/2-5,height-22));
            else {
                auto p=art::fit_model(id,0,{r.left+6,r.top+6,r.right-6,r.bottom-20},69);
                art::draw_model(dc,id,team,0,p.x,p.y,p.half,0);
            }
            RestoreDC(dc,saved);
            text(dc,{r.left+6,r.bottom-21,r.right-4,r.bottom-2},tag(id),f.code,current ? mint:over ? paper:dim);
            if(current) {
                fill(dc,{r.right-12,r.bottom-12,r.right-6,r.bottom-6},mint);
                border(dc,r,mint);
            } else if(over) border(dc,r,muted);
        }
        const int y=h-102;
        const auto n=pages(),start=x+47,end=right-49;
        control(dc,{x,y,x+41,y+30},Item::page,(page+n-1)%n,L"<");
        control(dc,{right-44,y,right-3,y+30},Item::page,(page+1)%n,L">");
        for(int i=0;i<n;++i) {
            RECT r{start+i*(end-start)/n,y,start+(i+1)*(end-start)/n-3,y+30};
            control(dc,r,Item::page,i,n==2 ? i ? L"33 – 64":L"01 – 32":number(i+1),i==page,f.small);
        }
    }
    void preview(HDC dc,RECT r,int id,bool selected_mark) {
        int saved=SaveDC(dc);
        IntersectClipRect(dc,r.left,r.top,r.right,r.bottom);
        const int w=r.right-r.left,h=r.bottom-r.top,cx=(r.left+r.right)/2;
        fill(dc,r,ink(0x263845));
        for(int i=-10;i<=10;++i) {
            const auto x=cx+i*58;
            line(dc,x,r.top,x+2*h,r.bottom,ink(0x2d424e));
            line(dc,x,r.top,x-2*h,r.bottom,ink(0x2d424e));
        }
        if(terrain()) {
            const int radius=std::min(w/2-22,h-24);
            land::draw_sample(dc,id,cx,r.top+h/2,radius);
        } else {
            auto p=art::fit_model(id,heading,inset(r,42,14));
            const int y=p.y,width=std::min(w/3,p.half);
            for (int s:{-1,1}) {
                line(dc,p.x-width,y,p.x,y+s*width/2,ink(0x537480));
                line(dc,p.x+width,y,p.x,y+s*width/2,ink(0x537480));
            }
            art::draw_model(dc,id,team,heading,p.x,y,p.half,motion);
            control(dc,{r.left+8,r.top+h/2-16,r.left+37,r.top+h/2+16},Item::turn,-1,L"<");
            control(dc,{r.right-37,r.top+h/2-16,r.right-8,r.top+h/2+16},Item::turn,1,L">");
            control(dc,{r.right-74,r.bottom-30,r.right-7,r.bottom-6},Item::team,0,team ? L"Red":L"Teal",false,f.small);
            text(dc,{r.left+10,r.bottom-28,r.right,r.bottom-6},directions[heading],f.code,muted);
        }
        if(selected_mark) text(dc,{r.left+10,r.top+3,r.right,r.top+26},L"AUTO",f.code,brass);
        RestoreDC(dc,saved);
    }
    void inspect(HDC dc,int left,int right,int h) {
        const int width=right-left;
        const int bottom=h-72;
        fill(dc,{left,79,right,bottom},panel);
        const int x=left+14,end=right-14;
        const int id=resolved();
        const auto title=(!chosen && terrain()) ? L"Automatic":name(id);
        text(dc,{x,82,end-64,120},title,f.title,paper);
        text(dc,{x,82,end,120},L"#"+tag(chosen),f.code,brass,DT_RIGHT);
        const int step=h<675 ? 33:38;
        const int y=bottom-79-5*step;
        const int picture_end=behavior() ? y-41:terrain() ? bottom-202:bottom-135;
        if(!chosen && terrain()) {
            fill(dc,{left,121,right,picture_end},button);
            text(dc,{x,121,end,picture_end},L"Use the scene palette",f.label,mint,DT_CENTER);
        } else preview(dc,{left,121,right,picture_end},id,!chosen);
        if(behavior()) {
            text(dc,{x,y-36,end-62,y-2},L"Behavior   /   "+number(type.behavior),f.label,muted);
            control(dc,{end-62,y-32,end,y-6},Item::reset,0,L"Reset",false,f.small);
            for(int row=0;row<5;++row) {
                const int t=y+row*step,split=x+width*27/100;
                const bool available=enabled(row);
                const auto choice=rts::behavior_choice(type.behavior,row);
                const RECT r{split,t,end,t+step-4};
                text(dc,{x,t,split,t+step-4},axis_names[row],f.label,available ? row==axis ? mint:muted:dim);
                fill(dc,r,available ? row==axis ? selected:button:bg);
                hits.push_back({Item::axis,row,r});
                if(available) {
                    text(dc,{split,t,split+28,t+step-4},L"<",f.label,mint,DT_CENTER);
                    text(dc,{end-28,t,end,t+step-4},L">",f.label,mint,DT_CENTER);
                }
                text(dc,inset(r,25,0),wide(rts::behavior_option_name(row,choice)),f.label,available ? paper:dim,DT_CENTER);
            }
            const std::wstring detail=enabled(axis) ?
                wide(rts::behavior_option_description(axis,rts::behavior_choice(type.behavior,axis))) :
                axis>=3 && !mobile(type.role) ? L"Buildings use Hold stance and Ground travel." :
                L"Set weapon damage, range and cooldown to enable combat options.";
            text(dc,{x,bottom-70,end,bottom-4},detail,f.normal,muted,DT_WORDBREAK);
        } else if (terrain()) {
            const int t=picture_end+12;
            text(dc,{x,t,end,t+23},chosen ? std::wstring(ground_names[category_for(id)])+L" terrain":L"Follow scene",f.label,mint);
            text(dc,{x,t+26,end,t+76},chosen ? L"Use the same surface on adjacent tiles to see how the texture repeats.":
                 L"Terrain keeps the default material supplied by the active scene look.",f.normal,muted,DT_WORDBREAK);
            if(chosen) {
                const int r=std::min(34,(width-24)/6);
                const int cx=(left+right)/2,cy=bottom-59;
                for(int j=-1;j<=1;++j) for(int i=-1;i<=1;++i)
                    land::draw_sample(dc,id,cx+(i-j)*r,cy+(i+j)*(r/2),r);
            }
        } else {
            const int t=picture_end+15;
            text(dc,{x,t,end,t+23},family_name((id-1)/per_family()),f.label,mint);
            text(dc,{x,t+31,end,bottom-8},L"Rotate the preview with Q and E. The team color and facing here are only for inspecting the model.",f.normal,muted,DT_WORDBREAK);
        }
    }
    int category_for(int id) const {
        const auto family_index=(id-1)/land::variants_per_family;
        int c=0; while(c<5 && starts[c+1]<=family_index) ++c;
        return c;
    }
    void render(HDC dc,int w,int h) {
        hits.clear();
        SelectObject(dc,GetStockObject(DC_PEN)); SetBkMode(dc,TRANSPARENT);
        fill(dc,{0,0,w,h},bg);
        const int split=w-std::clamp(w/3,310,450);
        fill(dc,{20,17,24,51},mint);
        text(dc,{36,8,split,57},terrain() ? L"Terrain library":behavior() ? L"Unit loadout":L"Model library",f.heading,paper);
        text(dc,{220,13,split-4,55},behavior() ? wide(type.name):number(count())+(terrain() ? L" surfaces":L" models"),f.label,muted);
        text(dc,{split,12,w-173,55},input<0 ? L"Type an ID to jump":L"ID   "+number(input),f.normal,input<0 ? muted:brass,DT_RIGHT);
        if(mode==Mode::model) control(dc,{w-155,16,w-20,51},Item::reveal,0,L"Show selected");
        else control(dc,{w-155,16,w-20,51},Item::automatic,0,L"Automatic",!chosen);
        fill(dc,{20,64,w-20,65},rule);
        browse(dc,split-10,h);
        inspect(dc,split+5,w-20,h);
        fill(dc,{20,h-60,w-20,h-59},rule);
        const auto hover=target(cursor);
        std::wstring message=L"Click a tile to select     /     Wheel to change page     /     Enter to apply";
        if(hover.kind==Item::thumb) message=name(hover.value)+L"     /     #"+tag(hover.value);
        if(hover.kind==Item::tab) message=family_name(hover.value);
        if(invalid_input()) message=L"Enter an ID from "+number(minimum())+L" to "+number(count())+L".";
        text(dc,{20,h-53,w-300,h-9},message,f.normal,invalid_input() ? brass:hover.kind==Item::thumb ? mint:muted);
        control(dc,{w-282,h-48,w-173,h-13},Item::cancel,0,L"Cancel");
        control(dc,{w-163,h-48,w-20,h-13},Item::apply,0,terrain() ? L"Use surface":behavior() ? L"Apply loadout":L"Use model");
    }
    void paint(HDC dest,RECT area) {
        const int width=area.right-area.left,height=area.bottom-area.top;
        if(!dest || width<=0 || height<=0) return;
        HDC dc=CreateCompatibleDC(dest);
        HBITMAP bitmap=CreateCompatibleBitmap(dest,width,height);
        if(dc && bitmap) {
            auto old=SelectObject(dc,bitmap);
            render(dc,width,height);
            BitBlt(dest,area.left,area.top,width,height,dc,0,0,SRCCOPY);
            SelectObject(dc,old);
        }
        if(bitmap) DeleteObject(bitmap);
        if(dc) DeleteDC(dc);
    }
    void browse_page(int step) { page=(page+pages()+step)%pages(); }
    void change(int delta) {
        if(!enabled(axis)) return;
        const auto n=rts::behavior_options(axis);
        type.behavior=rts::with_behavior_choice(type.behavior,axis,(rts::behavior_choice(type.behavior,axis)+n+delta)%n);
        if(!chosen && axis==4) choose(0);
    }
    void option_menu(HWND owner,RECT r) {
        if(!enabled(axis)) return;
        auto menu=CreatePopupMenu();
        if(!menu) return;
        const int active=rts::behavior_choice(type.behavior,axis);
        for(int i=0;i<rts::behavior_options(axis);++i) {
            auto caption=wide(rts::behavior_option_name(axis,i));
            AppendMenuW(menu,MF_STRING | (i==active ? MF_CHECKED:0),i+1,caption.c_str());
        }
        POINT anchor{r.left,r.bottom};
        ClientToScreen(owner,&anchor);
        const auto result=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY,anchor.x,anchor.y,0,owner,nullptr);
        if(result) {
            type.behavior=rts::with_behavior_choice(type.behavior,axis,result-1);
            if(!chosen && axis==4) choose(0);
        }
        DestroyMenu(menu);
    }
    void click(HWND owner,POINT p) {
        auto hit=target(p);
        if(hit.kind==Item::apply && invalid_input()) return;
        input=-1;
        switch(hit.kind) {
        case Item::automatic: choose(0);break;
        case Item::reveal: choose(chosen);break;
        case Item::cancel: EndDialog(owner,IDCANCEL);return;
        case Item::apply: EndDialog(owner,IDOK);return;
        case Item::tab: family=hit.value;page=0;break;
        case Item::group: family=starts[hit.value];page=0;break;
        case Item::thumb: choose(hit.value);break;
        case Item::page: page=hit.value;break;
        case Item::turn: heading=(heading+8+hit.value)%8;break;
        case Item::team: team^=1;break;
        case Item::axis:
            axis=hit.value;
            if(p.x<hit.area.left+30) change(-1);
            else if(p.x>=hit.area.right-30) change(1);
            else option_menu(owner,hit.area);
            break;
        case Item::reset: type.behavior=0;if(!chosen) choose(0);break;
        default:break;
        }
        InvalidateRect(owner,nullptr,FALSE);
    }
    void key(HWND owner,int k) {
        if(k>=VK_NUMPAD0 && k<=VK_NUMPAD9) k=k-VK_NUMPAD0+'0';
        if((k>='0' && k<='9') || k==VK_BACK) {
            const auto now=GetTickCount();
            if(k==VK_BACK) input=std::max(0,input/10);
            else {
                if(now-input_time>1600 || input<0 || input>=1000) input=0;
                input=input*10+(k-'0');
            }
            input_time=now;
            if(!invalid_input()) choose(input);
        } else {
            if(k==VK_RETURN && invalid_input()) return;
            input=-1;
            int item=(resolved()>=first() && resolved()<first()+page_size) ? resolved():first();
            switch(k) {
            case VK_ESCAPE: EndDialog(owner,IDCANCEL);return;
            case VK_RETURN: EndDialog(owner,IDOK);return;
            case VK_HOME: choose(1);break;
            case VK_END: choose(count());break;
            case VK_PRIOR: browse_page(-1);break;
            case VK_NEXT: browse_page(1);break;
            case VK_RIGHT: case VK_LEFT: case VK_UP: case VK_DOWN:
                choose(std::clamp(item+(k==VK_RIGHT ? 1:k==VK_LEFT ? -1:k==VK_DOWN ? columns:-columns),1,count()));
                break;
            case 'Q': case 'E': heading=(heading+(k=='Q' ? 7:1))%8;break;
            case 'T': team^=1;break;
            case VK_TAB: if(behavior()) axis=(axis+1)%5;break;
            case VK_OEM_MINUS: case VK_OEM_PLUS: if(behavior()) change(k==VK_OEM_PLUS ? 1:-1);break;
            default:break;
            }
        }
        InvalidateRect(owner,nullptr,FALSE);
    }
};

INT_PTR CALLBACK dialog(HWND w,UINT msg,WPARAM wp,LPARAM lp) {
    auto* state=reinterpret_cast<Catalog*>(GetWindowLongPtrW(w,DWLP_USER));
    if(msg==WM_INITDIALOG) {
        state=reinterpret_cast<Catalog*>(lp);
        SetWindowLongPtrW(w,DWLP_USER,lp);
        SetWindowTextW(w,state->terrain() ? L"Terrain library":state->behavior() ? L"Unit loadout":L"Model library");
        MONITORINFO monitor{};monitor.cbSize=sizeof monitor;
        GetMonitorInfoW(MonitorFromWindow(GetWindow(w,GW_OWNER),MONITOR_DEFAULTTONEAREST),&monitor);
        const auto work=monitor.rcWork;
        int width=work.right-work.left,height=work.bottom-work.top;
        const int ww=std::min(1260,width-12),hh=std::min(835,height-10);
        SetWindowPos(w,nullptr,work.left+(width-ww)/2,work.top+(height-hh)/2,ww,hh,SWP_NOZORDER);
        if(!state->terrain()) SetTimer(w,1,100,nullptr);
        SetFocus(w);
        return FALSE;
    }
    if(!state) return FALSE;
    switch(msg) {
    case WM_GETDLGCODE:
        SetWindowLongPtrW(w,DWLP_MSGRESULT,DLGC_WANTALLKEYS);return TRUE;
    case WM_ERASEBKGND: return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps{};RECT area{};GetClientRect(w,&area);
        HDC dc=BeginPaint(w,&ps);
        state->paint(dc,area);
        EndPaint(w,&ps);return TRUE;
    }
    case WM_MOUSEMOVE: {
        POINT now{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        const auto was=state->target(state->cursor),hit=state->target(now);
        state->cursor=now;
        if(was.kind!=hit.kind || was.value!=hit.value) InvalidateRect(w,nullptr,FALSE);
        if(hit.kind!=Item::none) SetCursor(LoadCursorW(nullptr,IDC_HAND));
        return TRUE;
    }
    case WM_LBUTTONDOWN: state->click(w,{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)});return TRUE;
    case WM_MOUSEWHEEL:
        state->wheel+=GET_WHEEL_DELTA_WPARAM(wp);
        while(state->wheel>=WHEEL_DELTA) { state->wheel-=WHEEL_DELTA;state->browse_page(-1); }
        while(state->wheel<=-WHEEL_DELTA) { state->wheel+=WHEEL_DELTA;state->browse_page(1); }
        InvalidateRect(w,nullptr,FALSE);return TRUE;
    case WM_TIMER: {
        int family=(state->resolved()-1)/art::models_per_family;
        if(family==2 || family==3 || family==5) {
            state->motion=(state->motion+2)%40;
            InvalidateRect(w,nullptr,FALSE);
        }
        return TRUE;
    }
    case WM_KEYDOWN: state->key(w,int(wp));return TRUE;
    case WM_COMMAND:
        if(LOWORD(wp)==IDOK || LOWORD(wp)==IDCANCEL) {
            state->key(w,LOWORD(wp)==IDOK ? VK_RETURN:VK_ESCAPE);return TRUE;
        }
        break;
    case WM_CLOSE: EndDialog(w,IDCANCEL);return TRUE;
    }
    return FALSE;
}
bool show(HWND owner,Catalog& state) {
    struct alignas(DWORD) Template {
        DLGTEMPLATE dialog{};
        WORD menu{},cls{},title{};
    } skin;
    skin.dialog.style=WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
    skin.dialog.cx=500;skin.dialog.cy=320;
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&skin.dialog,owner,dialog,
                                   reinterpret_cast<LPARAM>(&state))==IDOK;
}
} // namespace

bool edit_loadout(HWND owner,rts::Type& type) {
    Catalog state(Mode::loadout,int(type.art),&type);
    if(!show(owner,state)) return false;
    type.art=state.chosen;
    type.behavior=state.type.behavior;
    return true;
}
int select_model(HWND owner,int current) {
    Catalog state(Mode::model,current);
    return show(owner,state) ? state.chosen:-1;
}
int select_surface(HWND owner,int current) {
    Catalog state(Mode::terrain,current);
    return show(owner,state) ? state.chosen:-1;
}
void paint_catalog(HDC dc,RECT bounds,const rts::Type* loadout,int surface) {
    Catalog state(loadout ? Mode::loadout:Mode::terrain,loadout ? int(loadout->art):surface,loadout);
    state.paint(dc,bounds);
}
} // namespace sy
