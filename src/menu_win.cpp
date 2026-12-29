#include "menu_win.hpp"
#include "studio_win.hpp"
#include "rts_player_win.hpp"
#include <commdlg.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cwchar>
#include <string_view>
#include <utility>

namespace sy {
namespace {
constexpr std::array labels{L"Inactive", L"Single player", L"Host game", L"Join game", L"Continue",
                            L"Settings", L"Credits", L"Quit", L"Go to screen", L"Return to main menu"};
constexpr std::array names{L"Title", L"Text", L"Button"};
std::wstring wide(std::string_view text) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), int(text.size()), nullptr, 0);
    std::wstring s(n, 0);
    if (n) MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), int(text.size()), s.data(), n);
    return s;
}
std::string utf8(std::wstring_view text) {
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, 0);
    if (n) WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), int(text.size()), s.data(), n, nullptr, nullptr);
    return s;
}
void message(HWND w, const std::wstring& s) {
    MessageBoxW(w, s.c_str(), L"Menu designer", MB_OK | MB_ICONWARNING);
}
COLORREF color(std::uint32_t c) { return RGB(c >> 16, c >> 8, c); }
void paint_rect(HDC dc, RECT r, COLORREF c) {
    SetDCBrushColor(dc, c);
    FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}
void border(HDC dc, RECT r, COLORREF c) {
    SetDCBrushColor(dc, c);
    FrameRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}
RECT bounds(RECT area, const MenuItem& e) {
    const auto x = [&](int v) { return area.left + MulDiv(v, area.right - area.left, menu_width); };
    const auto y = [&](int v) { return area.top + MulDiv(v, area.bottom - area.top, menu_height); };
    return {x(e.x), y(e.y), x(e.x + e.width), y(e.y + e.height)};
}
int hit(const MenuScreen& screen, RECT area, POINT mouse, bool playing) {
    if (!PtInRect(&area, mouse)) return -1;
    return menu_hit(screen, MulDiv(mouse.x - area.left, menu_width, area.right - area.left),
                    MulDiv(mouse.y - area.top, menu_height, area.bottom - area.top), playing);
}
bool active(const MenuItem& e, bool saved) {
    return e.type == MenuType::button && e.action != MenuAction::none &&
           (saved || e.action != MenuAction::resume);
}

// An opt-in swatch keeps the existing .symenu format portable. It gets the
// same project geometry, materials and models as the playable opening level.
constexpr unsigned level_swatch=0x0c1d25;
struct Cover {
    const Project* project{};
    const SceneLook* look{};
    int width{},height{};
    std::vector<std::uint32_t> image;
    static double smooth(double v) {
        v=std::clamp(v,0.,1.);
        return v*v*(3.-2.*v);
    }
    bool paint(HDC dc,RECT area,const MenuScreen& screen) {
        if(!project || screen.role!=MenuRole::entry || screen.background!=level_swatch) return false;
        const auto& p=*project;
        if(p.width<=0 || p.height<=0 || p.terrain.size()!=std::size_t(p.width)*p.height) return false;
        const int w=area.right-area.left,h=area.bottom-area.top;
        BITMAPINFO info{};
        info.bmiHeader={sizeof(BITMAPINFOHEADER),w,-h,1,32,BI_RGB};
        if(width!=w || height!=h || image.empty()) {
            WorldView view;
            view.set_look(look);
            Camera camera;
            const int desired=std::clamp(w/(p.skirmish ? 52:43),8,46);
            while(camera.zoom<600 && view.pitch(area,p,camera)<desired) camera.zoom+=10;
            Cell anchor{p.width/2,p.height/2};
            if(p.skirmish && !p.skirmish->starts.empty()) {
                anchor=p.skirmish->starts.front().cell;
                anchor.x+=4;
            } else if(p.scene && !p.scene->pieces.empty()) {
                auto it=std::ranges::find_if(p.scene->pieces,[&](const auto& piece){
                    const auto role=p.scene->kinds.at(piece.kind).role;
                    return role==realm::hall || role==realm::leader;
                });
                if(it!=p.scene->pieces.end()) anchor=it->cell;
                anchor.x+=p.scene->mode==realm::settlement ? 1:4;
            }
            anchor.x=std::clamp(anchor.x,0,p.width-1);
            view.center_cell(area,p,camera,anchor);
            camera.pan_x+=w*17/100;
            camera.pan_y+=h*9/100;
            Snapshot empty;
            const int saved=SaveDC(dc);
            view.draw(dc,area,p,p.scene||p.skirmish ? &empty:nullptr,camera,{},0,false,false);
            if(p.scene) draw_scene(dc,area,p,*p.scene,view,camera,-1,false);
            else if(p.skirmish) draw_rts_overlay(dc,area,p,*p.skirmish,view,camera);
            RestoreDC(dc,saved);
            GdiFlush();
            auto old=GetCurrentObject(dc,OBJ_BITMAP);
            auto other=CreateCompatibleBitmap(dc,1,1);
            if(!other) return false;
            SelectObject(dc,other);
            image.resize(std::size_t(w)*h);
            const auto lines=GetDIBits(dc,static_cast<HBITMAP>(old),0,h,image.data(),&info,DIB_RGB_COLORS);
            SelectObject(dc,old);
            DeleteObject(other);
            if(lines!=h) { image.clear();return false; }
            width=w;height=h;
            // Shade the title and controls. The map shows through gradually
            // from left to right and fades at the top and bottom edges.
            for(int y=0;y<h;++y) {
                const double v=(y+.5)/h;
                const double weight=(.14+.86*smooth((v-.04)/.36))*(1.-.85*smooth((v-.76)/.26));
                for(int x=0;x<w;++x) {
                    const double u=(x+.5)/w;
                    const double ramp=smooth((u-.28+.07*(v-.45))/.37);
                    const double opacity=ramp*weight*(1.-.3*smooth((u-.91)/.12));
                    auto& pixel=image[std::size_t(y)*w+x];
                    auto component=[&](int shift,double shade) {
                        const double base=((level_swatch>>shift)&255)*(.66+.38*(1.-v));
                        const auto value=((pixel>>shift)&255)*shade;
                        return std::uint32_t(std::clamp(base+(value-base)*opacity,0.,255.))<<shift;
                    };
                    pixel=component(16,1.03)|component(8,1.)|component(0,.99);
                }
            }
        }
        SetDIBitsToDevice(dc,area.left,area.top,w,h,0,0,0,h,image.data(),&info,DIB_RGB_COLORS);
        return true;
    }
};

// Live canvas and player share the text, button and hit-test layout code.
void render(HDC destination, RECT area, const MenuScreen& screen, int selected, bool editor, bool saved,Cover& cover) {
    int width = area.right - area.left, height = area.bottom - area.top;
    if (width <= 0 || height <= 0) return;
    auto buffer = CreateCompatibleDC(destination);
    auto bitmap = CreateCompatibleBitmap(destination, width, height);
    if (!buffer || !bitmap) {
        if (buffer) DeleteDC(buffer);
        if (bitmap) DeleteObject(bitmap);
        return;
    }
    const auto original = SelectObject(buffer, bitmap);
    SetBkMode(buffer, TRANSPARENT);
    const RECT canvas{0, 0, width, height};
    const bool artwork=cover.paint(buffer,canvas,screen);
    if(!artwork) paint_rect(buffer, canvas, color(screen.background));
    for (int i = 0; i < int(screen.items.size()); ++i) {
        const auto& e = screen.items[i];
        auto r = bounds(canvas, e);
        const bool button = e.type == MenuType::button;
        const bool enabled = !button || editor || active(e, saved);
        const bool focus = !editor && i == selected && enabled;
        if (button) {
            if(artwork) paint_rect(buffer,{r.left,r.top+4,r.right,r.bottom+4},RGB(6,17,22));
            paint_rect(buffer, r, color(e.fill));
            if (focus) {
                border(buffer, r, color(e.ink));
                paint_rect(buffer, {r.left, r.top, r.left + 4, r.bottom}, color(e.ink));
            } else if(artwork) border(buffer,r,enabled ? RGB(70,104,119):RGB(48,76,89));
        } else if(artwork && e.type==MenuType::title && r.top>=12) {
            const int span=std::min<int>(r.right-r.left,MulDiv(66,width,menu_width));
            const int thick=std::max(2,MulDiv(4,height,menu_height));
            paint_rect(buffer,{r.left,r.top-thick,r.left+span*2/3,r.top},RGB(89,221,195));
            paint_rect(buffer,{r.left+span*3/4,r.top-thick,r.left+span,r.top},RGB(247,186,101));
        }
        auto face = CreateFontW(-MulDiv(e.font_size, height, menu_height), 0, 0, 0,
            e.type == MenuType::title ? FW_BOLD : button ? FW_SEMIBOLD : FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        auto old = SelectObject(buffer, face);
        SetTextColor(buffer, enabled ? color(e.ink) : RGB(129, 142, 147));
        const auto text = wide(e.text);
        UINT flags = DT_NOPREFIX | DT_END_ELLIPSIS | (button ? DT_CENTER : DT_LEFT);
        flags |= e.type == MenuType::text ? DT_WORDBREAK : DT_VCENTER | DT_SINGLELINE;
        if(artwork && !button) {
            RECT shadow=r;
            OffsetRect(&shadow,1,std::max(1,MulDiv(2,height,menu_height)));
            SetTextColor(buffer,RGB(4,15,19));
            DrawTextW(buffer,text.c_str(),int(text.size()),&shadow,flags);
            SetTextColor(buffer,color(e.ink));
        }
        DrawTextW(buffer, text.c_str(), int(text.size()), &r, flags);
        SelectObject(buffer, old);
        DeleteObject(face);
    }
    if (editor && selected >= 0 && selected < int(screen.items.size())) {
        auto r = bounds(canvas, screen.items[selected]);
        border(buffer, r, RGB(255, 192, 70));
        paint_rect(buffer, {r.right - 6, r.bottom - 6, r.right, r.bottom}, RGB(255, 192, 70));
    }
    BitBlt(destination, area.left, area.top, width, height, buffer, 0, 0, SRCCOPY);
    SelectObject(buffer, original);
    DeleteObject(bitmap);
    DeleteDC(buffer);
}

INT_PTR modal(HWND parent, DLGPROC proc, void* state) {
    struct alignas(DWORD) EmptyDialog {
        DLGTEMPLATE dialog;
        WORD menu{}, class_name{}, title{};
    } t{};
    t.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
    t.dialog.cx = 360;
    t.dialog.cy = 200;
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &t.dialog, parent, proc,
                                   reinterpret_cast<LPARAM>(state));
}
void position(HWND window, int w, int h) {
    RECT box{0, 0, w, h}, parent{};
    AdjustWindowRectEx(&box, DWORD(GetWindowLongPtrW(window, GWL_STYLE)), FALSE,
                       DWORD(GetWindowLongPtrW(window, GWL_EXSTYLE)));
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromWindow(GetParent(window), MONITOR_DEFAULTTONEAREST), &monitor);
    const auto& work = monitor.rcWork;
    if (!GetWindowRect(GetParent(window), &parent)) parent = work;
    const int width = box.right - box.left, height = box.bottom - box.top;
    const auto x = std::clamp((parent.left + parent.right - width) / 2, work.left,
                              std::max(work.left, work.right - width));
    const auto y = std::clamp((parent.top + parent.bottom - height) / 2, work.top,
                              std::max(work.top, work.bottom - height));
    SetWindowPos(window, nullptr, x, y, width, height, SWP_NOZORDER);
}

struct Player {
    const MenuDocument& menu;
    bool saved;
    Cover cover{};
    int page{}, focus{-1}, pressed{-1};
    const MenuScreen& screen() const { return menu.screens[page]; }
    void focus_next(int delta) {
        int count = int(screen().items.size());
        for (int i = 0; i < count; ++i) {
            focus = (focus + delta + count) % count;
            if (active(screen().items[focus], saved)) return;
        }
        focus = -1;
    }
    void enter(HWND w) {
        focus = pressed = -1;
        focus_next(1);
        SetWindowTextW(w, wide(screen().name).c_str());
        InvalidateRect(w, nullptr, FALSE);
    }
    void choose(HWND w) {
        auto action = activate_menu(menu, page, focus, saved);
        if (action == MenuAction::navigate) enter(w);
        else if (action != MenuAction::none) EndDialog(w, static_cast<int>(action));
    }
};
INT_PTR CALLBACK player_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(w, DWLP_USER, lp);
        position(w, menu_width, menu_height);
        reinterpret_cast<Player*>(lp)->enter(w);
        return TRUE;
    }
    auto* p = reinterpret_cast<Player*>(GetWindowLongPtrW(w, DWLP_USER));
    if (!p) return FALSE;
    RECT area{};
    GetClientRect(w, &area);
    switch (msg) {
    case WM_ERASEBKGND: return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        render(BeginPaint(w, &ps), area, p->screen(), p->focus, false, p->saved,p->cover);
        EndPaint(w, &ps);
        return TRUE;
    }
    case WM_MOUSEMOVE:
    case WM_LBUTTONUP:
    case WM_LBUTTONDOWN: {
        int k = hit(p->screen(), area, {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}, true);
        if (k >= 0 && !active(p->screen().items[k], p->saved)) k = -1;
        if (k >= 0) {
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            if (k != p->focus) { p->focus = k; InvalidateRect(w, nullptr, FALSE); }
        }
        if (msg == WM_LBUTTONDOWN) p->pressed = k;
        if (msg == WM_LBUTTONUP) {
            bool accept = p->pressed == k && k >= 0;
            p->pressed = -1;
            if (accept) p->choose(w);
        }
        return TRUE;
    }
    case WM_GETDLGCODE:
        SetWindowLongPtrW(w, DWLP_MSGRESULT, DLGC_WANTALLKEYS);
        return TRUE;
    case WM_KEYDOWN:
        switch (wp) {
        case VK_TAB: case VK_RIGHT: case VK_DOWN: case VK_LEFT: case VK_UP:
            p->focus_next(wp == VK_UP || wp == VK_LEFT || (wp == VK_TAB && GetKeyState(VK_SHIFT) < 0) ? -1 : 1);
            InvalidateRect(w, nullptr, FALSE);
            return TRUE;
        case VK_RETURN: case VK_SPACE: p->choose(w); return TRUE;
        case VK_ESCAPE:
            if (p->page) { p->page = 0; p->enter(w); }
            else EndDialog(w, 0);
            return TRUE;
        }
        break;
    case WM_COMMAND:
        if (LOWORD(wp) == IDOK) { p->choose(w); return TRUE; }
        if (LOWORD(wp) == IDCANCEL) { EndDialog(w, 0); return TRUE; }
        break;
    case WM_CLOSE: EndDialog(w, 0); return TRUE;
    }
    return FALSE;
}
MenuAction run_player(HWND parent, const MenuDocument& menu, bool can_continue, int page,
                      const Project* project,const SceneLook* look) {
    std::string error;
    if (!validate_menu(menu, error)) { message(parent, wide(error)); return MenuAction::none; }
    Player p{menu, can_continue, {project,look},page};
    auto result = modal(parent, player_proc, &p);
    if (result < 0 || result > static_cast<int>(MenuAction::return_main) ||
        result == static_cast<int>(MenuAction::navigate)) return MenuAction::none;
    return static_cast<MenuAction>(result);
}

enum Control {
    pages = 310, new_page, drop_page, import_file, preview, name_field, background, elements,
    caption, action, destination, pos_x, pos_y, size_x, size_y, font_size, ink, fill,
    add_title, add_text, add_button, copy_item, previous, next, remove_item, note, screen_role, level_art
};
constexpr RECT canvas{14, 88, 670, 457};
std::wstring hex(std::uint32_t value) {
    wchar_t s[12]{};
    std::swprintf(s, 12, L"%06X", unsigned(value));
    return s;
}
struct Editor {
    MenuDocument draft;
    std::filesystem::path file;
    Cover cover{};
    HWND w{};
    int page{}, selected{};
    bool binding{}, dragging{}, resizing{};
    POINT origin{};
    MenuItem before{};
    MenuScreen& screen() { return draft.screens[page]; }
    auto& items() { return screen().items; }
    MenuItem* item() { return selected >= 0 && selected < int(items().size()) ? &items()[selected] : nullptr; }
    HWND control(int id) { return GetDlgItem(w, id); }
    void text(int id, const std::wstring& str) { SetDlgItemTextW(w, id, str.c_str()); }
    std::string text(int id) {
        wchar_t str[1100]{};
        GetDlgItemTextW(w, id, str, int(std::size(str)));
        return utf8(str);
    }
    int number(int id, int base = 10) {
        const auto s = text(id);
        if (s.empty() || (base == 16 && s.size() != 6)) return -1;
        int v{};
        const auto end = s.data() + s.size();
        auto r = std::from_chars(s.data(), end, v, base);
        return r.ec == std::errc{} && r.ptr == end ? v : -1;
    }
    int combo(int id) { return int(SendDlgItemMessageW(w, id, CB_GETCURSEL, 0, 0)); }
    void choose(int id, int at) { SendDlgItemMessageW(w, id, CB_SETCURSEL, at, 0); }
    void widget(int id, const wchar_t* cls, const wchar_t* label, int x, int y, int width, int height,
                DWORD style = 0, DWORD ex = 0) {
        auto h = CreateWindowExW(ex, cls, label, WS_CHILD | WS_VISIBLE | style, x, y, width, height,
            w, reinterpret_cast<HMENU>(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
        SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
    }
    void button(int id, const wchar_t* value, int x, int y, int width) {
        widget(id, L"BUTTON", value, x, y, width, 27, WS_TABSTOP | BS_PUSHBUTTON);
    }
    void label(const wchar_t* value, int x, int y, int width) {
        widget(-1, L"STATIC", value, x, y, width, 19);
    }
    void field(int id, int x, int y, int width, int length, int h = 25) {
        widget(id, L"EDIT", L"", x, y, width, h, WS_TABSTOP |
            (h == 25 ? ES_AUTOHSCROLL : ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL), WS_EX_CLIENTEDGE);
        SendDlgItemMessageW(w, id, EM_SETLIMITTEXT, length, 0);
    }
    void dropdown(int id, int x, int y, int width) {
        widget(id, L"COMBOBOX", L"", x, y, width, 230, WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST);
    }
    void initialize() {
        SetWindowTextW(w, L"Menu designer");
        position(w, 965, 572);
        label(L"Screen", 14, 19, 50);
        dropdown(pages, 68, 14, 180);
        button(new_page, L"Add screen", 255, 11, 91);
        button(drop_page, L"Remove screen", 351, 11, 110);
        button(import_file, L"Import menu...", 482, 11, 110);
        button(preview, L"Preview", 599, 11, 93);
        button(IDOK, L"Save and close", 719, 11, 127);
        button(IDCANCEL, L"Cancel", 852, 11, 98);
        label(L"Name", 14, 54, 49);
        field(name_field, 68, 50, 180, 128);
        label(L"Background RGB", 264, 54, 106);
        field(background, 377, 50, 80, 6);
        label(L"Role", 475, 54, 43);
        dropdown(screen_role, 521, 50, 149);
        for (auto value : {L"Linked screen", L"Main menu", L"Pause screen", L"Debrief"})
            SendDlgItemMessageW(w, screen_role, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(value));
        label(L"Layer and keyboard order", 688, 56, 255);
        widget(elements, L"LISTBOX", L"", 688, 80, 262, 112, WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY |
               LBS_NOINTEGRALHEIGHT, WS_EX_CLIENTEDGE);
        label(L"Caption", 688, 202, 255);
        field(caption, 688, 221, 262, 1024, 58);
        label(L"Button action", 688, 290, 250);
        dropdown(action, 688, 309, 262);
        for (auto name : labels) SendDlgItemMessageW(w, action, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
        label(L"Destination screen", 688, 342, 250);
        dropdown(destination, 688, 362, 262);
        const wchar_t* axes[]{L"X", L"Y", L"Width", L"Height"};
        for (int i = 0; i < 4; ++i) {
            label(axes[i], 688 + i * 67, 400, 59);
            field(pos_x + i, 688 + i * 67, 420, 59, 3);
        }
        label(L"Font px", 688, 458, 68);
        label(L"Text RGB", 763, 458, 80);
        label(L"Fill RGB", 859, 458, 80);
        field(font_size, 688, 478, 64, 3);
        field(ink, 763, 478, 85, 6);
        field(fill, 859, 478, 90, 6);
        button(add_title, L"+ Title", 14, 475, 79);
        button(add_text, L"+ Text", 98, 475, 79);
        button(add_button, L"+ Button", 182, 475, 87);
        button(copy_item, L"Duplicate", 274, 475, 86);
        button(previous, L"Earlier", 376, 475, 82);
        button(next, L"Later", 463, 475, 82);
        button(remove_item, L"Delete item", 550, 475, 120);
        widget(level_art,L"BUTTON",L"Level backdrop",14,516,139,27,WS_TABSTOP|BS_AUTOCHECKBOX);
        widget(note, L"STATIC", L"Drag to position. Drag the gold corner to resize. On Main menu, use background 0C1D25 for level art.",
               163, 522, 785, 40);
        bind();
    }
    void update_backdrop() {
        EnableWindow(control(level_art),screen().role==MenuRole::entry);
        CheckDlgButton(w,level_art,screen().role==MenuRole::entry && screen().background==level_swatch ?
                       BST_CHECKED:BST_UNCHECKED);
    }
    void refresh() { InvalidateRect(w, &canvas, FALSE); }
    void numeric(const MenuItem& e) {
        text(pos_x, std::to_wstring(e.x));
        text(pos_y, std::to_wstring(e.y));
        text(size_x, std::to_wstring(e.width));
        text(size_y, std::to_wstring(e.height));
    }
    void bind() {
        binding = true;
        for (int id : {pages, destination}) {
            SendDlgItemMessageW(w, id, CB_RESETCONTENT, 0, 0);
            for (const auto& s : draft.screens)
                SendDlgItemMessageW(w, id, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wide(s.name).c_str()));
        }
        choose(pages, page);
        text(name_field, wide(screen().name));
        text(background, hex(screen().background));
        choose(screen_role, static_cast<int>(screen().role));
        update_backdrop();
        SendDlgItemMessageW(w, elements, LB_RESETCONTENT, 0, 0);
        for (auto& e : items()) {
            auto s = std::wstring(names[int(e.type)]) + L"    " + wide(e.text.substr(0, e.text.find_first_of("\r\n")));
            SendDlgItemMessageW(w, elements, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s.c_str()));
        }
        SendDlgItemMessageW(w, elements, LB_SETCURSEL, selected, 0);
        auto* e = item();
        for (int i = caption; i <= fill; ++i) EnableWindow(control(i), e != nullptr);
        for (int i : {copy_item, remove_item}) EnableWindow(control(i), e != nullptr);
        EnableWindow(control(previous), e && selected > 0);
        EnableWindow(control(next), e && selected + 1 < int(items().size()));
        EnableWindow(control(drop_page), draft.screens.size() > 1);
        text(caption, e ? wide(e->text) : L"");
        if (e) {
            numeric(*e);
            text(font_size, std::to_wstring(e->font_size));
            text(ink, hex(e->ink));
            text(fill, hex(e->fill));
            choose(action, int(e->action));
            choose(destination, e->target);
            EnableWindow(control(action), e->type == MenuType::button);
            EnableWindow(control(fill), e->type == MenuType::button);
            EnableWindow(control(destination), e->action == MenuAction::navigate);
        }
        binding = false;
        refresh();
    }
    bool sync(bool alert = true) {
        if (binding) return true;
        auto invalid = [&](const wchar_t* detail) {
            if (alert) message(w, detail);
            return false;
        };
        const auto name = text(name_field);
        int bg = number(background, 16);
        if (name.empty() || bg < 0) return invalid(L"Enter a screen name and six hexadecimal digits for its background.");
        screen().background = bg;
        screen().name = name;
        const auto role = static_cast<MenuRole>(std::max(0, combo(screen_role)));
        if (role != MenuRole::generic && std::any_of(draft.screens.begin(), draft.screens.end(),
                [&](auto& s) { return &s != &screen() && s.role == role; }))
            return invalid(L"Each special role can be assigned to one screen.");
        screen().role = role;
        update_backdrop();
        if (auto* e = item()) {
            MenuItem work = *e;
            work.text = text(caption);
            work.x = number(pos_x); work.y = number(pos_y);
            work.width = number(size_x); work.height = number(size_y);
            work.font_size = number(font_size);
            int foreground = number(ink, 16), panel = number(fill, 16);
            if (work.x < 0 || work.y < 0 || work.width < 8 || work.height < 8 ||
                work.x + work.width > menu_width || work.y + work.height > menu_height ||
                work.font_size < 8 || work.font_size > 128)
                return invalid(L"Use a rectangle at least 8 x 8 inside the 960 x 540 canvas, with a font from 8 to 128 px.");
            if (foreground < 0 || panel < 0) return invalid(L"Use six hexadecimal digits per colour, such as E2AB51.");
            work.ink = foreground; work.fill = panel;
            work.action = MenuAction(std::max(0, combo(action)));
            work.target = work.action == MenuAction::navigate ? std::max(0, combo(destination)) : 0;
            EnableWindow(control(destination), work.action == MenuAction::navigate);
            if (alert && work.text.find_first_not_of(" \r\n") == std::string::npos)
                return invalid(L"Enter a caption for this item.");
            *e = std::move(work);
        }
        refresh();
        return true;
    }
    void load() {
        wchar_t path[32768]{};
        OPENFILENAMEW pick{};
        pick.lStructSize = sizeof(pick);
        pick.hwndOwner = w;
        pick.lpstrFilter = L"Switchyard menu (*.symenu)\0*.symenu\0All files\0*.*\0";
        pick.lpstrFile = path;
        pick.nMaxFile = DWORD(std::size(path));
        pick.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetOpenFileNameW(&pick)) return;
        std::string error;
        if (!load_menu(path, draft, error)) { message(w, wide(error)); return; }
        page = selected = 0;
        bind();
        text(note, L"Imported into this project. Save and close to keep the new menu.");
    }
    void add(int id) {
        if (items().size() >= max_menu_items) { message(w, L"This screen already has 128 items."); return; }
        MenuItem e;
        if (id == copy_item && item()) {
            e = *item();
            e.x = std::min(menu_width - e.width, e.x + 24);
            e.y = std::min(menu_height - e.height, e.y + 24);
        } else {
            e.type = MenuType(id - add_title);
            e.text = utf8(names[int(e.type)]);
            e.font_size = e.type == MenuType::title ? 36 : 20;
            e.width = e.type == MenuType::button ? 240 : 400;
            e.action = e.type == MenuType::button ? MenuAction::single_player : MenuAction::none;
            for (int y = 16; y < menu_height - e.height; y += 8) {
                e.y = y;
                if (std::none_of(items().begin(), items().end(), [&](auto& existing) {
                    return existing.x + existing.width > e.x && existing.x < e.x + e.width &&
                           existing.y + existing.height > y && existing.y < y + e.height;
                })) break;
            }
        }
        selected = int(items().size());
        items().push_back(std::move(e));
    }
    void command(int id, int code) {
        if (binding) return;
        if (id == IDCANCEL) { EndDialog(w, IDCANCEL); return; }
        if (id == import_file) { load(); return; }
        if (id == pages && code == CBN_SELCHANGE) {
            const int n = combo(pages);
            if (!sync() || n < 0) { choose(pages, page); return; }
            page = n;
            selected = items().empty() ? -1 : 0;
        } else if (id == elements && code == LBN_SELCHANGE) {
            auto n = int(SendDlgItemMessageW(w, elements, LB_GETCURSEL, 0, 0));
            if (!sync()) { SendDlgItemMessageW(w, elements, LB_SETCURSEL, selected, 0); return; }
            selected = n;
        } else if(id==level_art && code==BN_CLICKED) {
            text(background,hex(IsDlgButtonChecked(w,level_art)==BST_CHECKED ? level_swatch:0x0c1923));
            text(note,cover.project ? L"Level art uses the opening map. Set a different background RGB value to disable it." :
                                      L"Choose an opening level to preview its backdrop. The setting will be saved with the menu.");
            return;
        } else if (code == EN_CHANGE || ((id == action || id == destination || id==screen_role) && code == CBN_SELCHANGE)) {
            sync(false);
            return;
        } else if (code != BN_CLICKED || id == pages || id == elements || id == action || id == destination) {
            return;
        } else if (id == remove_item && item()) {
            items().erase(items().begin() + selected);
            selected = std::min(selected, int(items().size()) - 1);
        } else if (id == drop_page && draft.screens.size() > 1) {
            for (auto& s : draft.screens) if (&s != &screen())
                for (auto& e : s.items) if (e.action == MenuAction::navigate && e.target == page) {
                    message(w, L"Remove or redirect the link from " + wide(s.name) + L" first.");
                    return;
                }
            draft.screens.erase(draft.screens.begin() + page);
            for (auto& s : draft.screens) for (auto& e : s.items)
                if (e.action == MenuAction::navigate && e.target > page) --e.target;
            page = 0;
            selected = items().empty() ? -1 : 0;
        } else if (!sync()) return;
        else if (id == IDOK || id == preview) {
            std::string err;
            if (!validate_menu(draft, err)) { message(w, wide(err)); return; }
            if (id == preview) {
                auto result = run_player(w, draft, true, page,cover.project,cover.look);
                text(note, result == MenuAction::none ? L"Preview closed." :
                    std::wstring(L"Preview button would run ") + labels[int(result)] + L".");
            } else if (file.empty() || save_menu(file, draft, err)) EndDialog(w, IDOK);
            else message(w, wide(err));
            return;
        } else if (id == new_page) {
            if (draft.screens.size() >= max_menu_screens) { message(w, L"This menu already has 32 screens."); return; }
            int n = int(draft.screens.size()) + 1;
            auto name = "Screen " + std::to_string(n);
            while (std::any_of(draft.screens.begin(), draft.screens.end(), [&](auto& s) { return name == s.name; }))
                name = "Screen " + std::to_string(++n);
            auto& s = draft.screens.emplace_back();
            s.name = name;
            s.items.push_back({MenuType::title, name, 60, 42, 840, 94, 48});
            s.items.push_back({MenuType::button, "Back", 60, 440, 235, 54, 20, 0xe8f2ef, 0x234658, MenuAction::navigate, page});
            selected = 0;
            page = int(draft.screens.size()) - 1;
        } else if (id >= add_title && id <= copy_item) add(id);
        else if ((id == previous || id == next) && item()) {
            int at = selected + (id == previous ? -1 : 1);
            if (at < 0 || at >= int(items().size())) return;
            std::swap(items()[at], items()[selected]);
            selected = at;
        } else return;
        bind();
    }
    void press(POINT p) {
        if (!PtInRect(&canvas, p) || !sync()) return;
        selected = hit(screen(), canvas, p, false);
        bind();
        if (!item()) return;
        auto r = bounds(canvas, *item());
        resizing = p.x >= r.right - 9 && p.y >= r.bottom - 9;
        origin = p;
        before = *item();
        dragging = true;
        SetCapture(w);
    }
    void move(POINT p) {
        if (!dragging || !item()) return;
        auto& e = *item();
        int dx = MulDiv(p.x - origin.x, menu_width, canvas.right - canvas.left);
        int dy = MulDiv(p.y - origin.y, menu_height, canvas.bottom - canvas.top);
        if (resizing) {
            e.width = std::clamp(before.width + dx, 8, menu_width - e.x);
            e.height = std::clamp(before.height + dy, 8, menu_height - e.y);
        } else {
            e.x = std::clamp(before.x + dx, 0, menu_width - e.width);
            e.y = std::clamp(before.y + dy, 0, menu_height - e.height);
        }
        binding = true;
        numeric(e);
        binding = false;
        refresh();
    }
};

INT_PTR CALLBACK editor_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(w, DWLP_USER, lp);
        auto& e = *reinterpret_cast<Editor*>(lp);
        e.w = w;
        e.binding = true;
        e.initialize();
        return TRUE;
    }
    auto* e = reinterpret_cast<Editor*>(GetWindowLongPtrW(w, DWLP_USER));
    if (!e) return FALSE;
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        auto dc = BeginPaint(w, &ps);
        render(dc, canvas, e->screen(), e->selected, true, true,e->cover);
        EndPaint(w, &ps);
        return TRUE;
    }
    case WM_COMMAND: e->command(LOWORD(wp), HIWORD(wp)); return TRUE;
    case WM_LBUTTONDOWN: e->press({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}); return TRUE;
    case WM_MOUSEMOVE: e->move({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}); return TRUE;
    case WM_LBUTTONUP:
        if (e->dragging) { e->dragging = false; ReleaseCapture(); }
        return TRUE;
    case WM_CAPTURECHANGED: e->dragging = false; return TRUE;
    case WM_CLOSE: EndDialog(w, IDCANCEL); return TRUE;
    }
    return FALSE;
}
} // namespace

MenuAction show_menu(HWND parent, const MenuDocument& menu, bool can_continue, MenuRole role,
                     const Project* project,const SceneLook* look) {
    const int page = menu_screen_for(menu, role);
    return page < 0 ? MenuAction::none : run_player(parent, menu, can_continue, page,project,look);
}
void paint_title(HDC dc,RECT area,const MenuDocument& menu,bool can_continue,const Project* project,const SceneLook* look) {
    const int page=menu_screen_for(menu,MenuRole::entry);
    if(page<0) return;
    Player p{menu,can_continue,{project,look},page};
    p.focus_next(1);
    render(dc,area,p.screen(),p.focus,false,can_continue,p.cover);
}
bool edit_menu(HWND parent, MenuDocument& doc, const std::filesystem::path& path,const Project* project,const SceneLook* look) {
    Editor editor{doc, path,{project,look}};
    if (editor.draft.screens.empty()) editor.draft = default_menu("New game");
    if (modal(parent, editor_proc, &editor) != IDOK) return false;
    doc = std::move(editor.draft);
    return true;
}
} // namespace sy
