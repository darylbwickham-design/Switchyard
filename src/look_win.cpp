#include "look_win.hpp"
#include "sample.hpp"
#include <commdlg.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cwchar>
#include <string_view>

namespace sy {
namespace {
constexpr RECT preview{15, 62, 655, 448};
enum Id {
    presets = 510, import_file, export_file, compare, reset, scenery,
    slider = 520, percent = 530, swatch = 540, hex = 550, weather_label = 570
};
constexpr const wchar_t* preset_names[]{
    L"Storm industrial", L"Sunlit quarry", L"Cold dusk", L"Neutral plain", L"Desert mesa", L"Alpine pass"
};
constexpr int custom_preset = int(std::size(preset_names));
constexpr const wchar_t* scenery_names[]{L"Industrial harbour", L"Open plain", L"Desert mesa", L"Alpine pass"};
struct Channel {
    const wchar_t* name;
    int SceneLook::*field;
};
struct Paint {
    const wchar_t* name;
    std::uint32_t SceneLook::*field;
};
constexpr Channel channels[]{
    {L"Ambient", &SceneLook::ambient}, {L"Saturation", &SceneLook::saturation},
    {L"Rain", &SceneLook::rain}, {L"Fog", &SceneLook::fog}, {L"Lamp glow", &SceneLook::lamp_glow}
};
constexpr Paint paints[]{
    {L"Light tint", &SceneLook::tint}, {L"Shadows", &SceneLook::shadows}, {L"Soil", &SceneLook::soil},
    {L"Grass", &SceneLook::grass}, {L"Road", &SceneLook::road}, {L"Concrete", &SceneLook::concrete},
    {L"Water", &SceneLook::water}, {L"Fog colour", &SceneLook::haze}, {L"Streetlight", &SceneLook::lamp}
};
constexpr int n_levels = int(std::size(channels)), n_colors = int(std::size(paints));
COLORREF rgb(std::uint32_t v) { return RGB(v >> 16, v >> 8, v); }
void report(HWND w, const std::string& s) {
    std::wstring message(s.begin(), s.end());
    MessageBoxW(w, message.c_str(), L"Scene lighting and palette", MB_OK | MB_ICONWARNING);
}
struct Dialog {
    const SceneLook& original;
    SceneLook draft;
    const Project& project;
    const std::filesystem::path& path;
    WorldView view{};
    HWND w{};
    bool syncing{};
    COLORREF custom[16]{};

    void repaint() { InvalidateRect(w, &preview, FALSE); }
    void add(int id, const wchar_t* cls, const wchar_t* title, int x, int y, int width, int height,
             DWORD style = 0, DWORD extended = 0) {
        auto hwnd = CreateWindowExW(extended, cls, title, WS_VISIBLE | WS_CHILD | style, x, y, width, height,
             w, reinterpret_cast<HMENU>(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
        SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
    }
    void button(int id, const wchar_t* title, int x, int width, DWORD style = BS_PUSHBUTTON) {
        add(id, L"BUTTON", title, x, 13, width, 27, WS_TABSTOP | style);
    }
    void update_level(int i) {
        int value = draft.*channels[i].field;
        SetScrollPos(GetDlgItem(w, slider + i), SB_CTL, value, TRUE);
        SetDlgItemInt(w, percent + i, value, FALSE);
    }
    void update_color(int i) {
        wchar_t label[12]{};
        std::swprintf(label, std::size(label), L"%06X", static_cast<unsigned>(draft.*paints[i].field));
        SetDlgItemTextW(w, hex + i, label);
        InvalidateRect(GetDlgItem(w, swatch + i), nullptr, FALSE);
    }
    void bind() {
        syncing = true;
        int selection = custom_preset;
        for (int i = 0; i < custom_preset; ++i) if (draft == look_preset(static_cast<LookPreset>(i))) selection = i;
        SendDlgItemMessageW(w, presets, CB_SETCURSEL, selection, 0);
        SendDlgItemMessageW(w, scenery, CB_SETCURSEL, static_cast<unsigned>(draft.style), 0);
        SetDlgItemTextW(w, weather_label, draft.style == WorldStyle::alpine ? L"Snow" : L"Rain");
        for (int i = 0; i < n_levels; ++i) update_level(i);
        for (int i = 0; i < n_colors; ++i) update_color(i);
        CheckDlgButton(w, compare, BST_UNCHECKED);
        syncing = false;
        repaint();
    }
    void initialize() {
        syncing = true;
        SetWindowTextW(w, L"Scene look   /   Scenery, lighting and palette");
        RECT box{0, 0, 960, 515}, parent{};
        AdjustWindowRectEx(&box, DWORD(GetWindowLongPtrW(w, GWL_STYLE)), FALSE, DWORD(GetWindowLongPtrW(w, GWL_EXSTYLE)));
        if (!GetWindowRect(GetParent(w), &parent)) SystemParametersInfoW(SPI_GETWORKAREA, 0, &parent, 0);
        int width = box.right - box.left, height = box.bottom - box.top;
        SetWindowPos(w, nullptr, (parent.left + parent.right - width) / 2, (parent.top + parent.bottom - height) / 2,
                     width, height, SWP_NOZORDER);
        add(-1, L"STATIC", L"Preset", 15, 20, 47, 19);
        add(presets, L"COMBOBOX", L"", 65, 16, 175, 195, WS_TABSTOP | CBS_DROPDOWNLIST);
        for (auto s : preset_names)
            SendDlgItemMessageW(w, presets, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s));
        SendDlgItemMessageW(w, presets, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Custom"));
        button(import_file, L"Import...", 252, 91);
        button(export_file, L"Save copy...", 351, 102);
        button(reset, L"Reset", 461, 69);
        button(compare, L"Show original", 548, 119, BS_AUTOCHECKBOX);
        button(IDOK, L"Save and close", 682, 150);
        button(IDCANCEL, L"Cancel", 844, 100);
        for (int i = 0; i < n_levels; ++i) {
            int y = 62 + i * 32;
            add(channels[i].field == &SceneLook::rain ? weather_label : -1, L"STATIC", channels[i].name, 681, y + 4, 75, 18);
            add(slider + i, L"SCROLLBAR", L"", 757, y + 3, 126, 18, WS_TABSTOP | SBS_HORZ);
            SetScrollRange(GetDlgItem(w, slider + i), SB_CTL, 0, 200, FALSE);
            add(percent + i, L"EDIT", L"", 894, y, 50, 23, WS_TABSTOP | ES_NUMBER, WS_EX_CLIENTEDGE);
            SendDlgItemMessageW(w, percent + i, EM_SETLIMITTEXT, 3, 0);
        }
        for (int i = 0; i < n_colors; ++i) {
            int y = 231 + 29 * i;
            add(-1, L"STATIC", paints[i].name, 681, y + 4, 111, 18);
            add(hex + i, L"EDIT", L"", 792, y, 90, 23, WS_TABSTOP, WS_EX_CLIENTEDGE);
            SendDlgItemMessageW(w, hex + i, EM_SETLIMITTEXT, 6, 0);
            add(swatch + i, L"BUTTON", paints[i].name, 894, y, 50, 23, WS_TABSTOP | BS_OWNERDRAW);
        }
        add(-1, L"STATIC", L"Scenery", 15, 470, 64, 21);
        add(scenery, L"COMBOBOX", L"", 78, 466, 161, 148, WS_TABSTOP | CBS_DROPDOWNLIST);
        for (auto name : scenery_names)
            SendDlgItemMessageW(w, scenery, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
        add(-1, L"STATIC", L"Scenery changes the terrain details and backdrop. Presets also set the palette and weather. Use 0 to 200% and six RGB digits.",
            253, 462, 401, 44);
        bind();
    }
    int number(int id, int radix) {
        char s[16]{};
        int n = GetDlgItemTextA(w, id, s, int(std::size(s)));
        if (!n || (radix == 16 && n != 6)) return -1;
        int value{};
        auto r = std::from_chars(s, s + n, value, radix);
        return r.ec == std::errc{} && r.ptr == s + n ? value : -1;
    }
    bool commit(bool alert) {
        auto p = draft;
        for (int i = 0; i < n_levels; ++i) {
            int n = number(percent + i, 10);
            if (n < 0 || n > 200) {
                if (alert) report(w, "Use whole percentages from 0 to 200.");
                return false;
            }
            p.*channels[i].field = n;
        }
        for (int i = 0; i < n_colors; ++i) {
            auto n = number(hex + i, 16);
            if (n < 0) {
                if (alert) report(w, "Enter six-digit RGB colours such as F3B675.");
                return false;
            }
            p.*paints[i].field = n;
        }
        if (draft == p) return true;
        draft = p;
        for (int i = 0; i < n_levels; ++i)
            SetScrollPos(GetDlgItem(w, slider + i), SB_CTL, draft.*channels[i].field, TRUE);
        SendDlgItemMessageW(w, presets, CB_SETCURSEL, custom_preset, 0);
        for (int i = 0; i < n_colors; ++i) InvalidateRect(GetDlgItem(w, swatch + i), nullptr, FALSE);
        CheckDlgButton(w, compare, BST_UNCHECKED);
        repaint();
        return true;
    }
    void scroll(HWND bar, int code, int position) {
        int i = GetDlgCtrlID(bar) - slider;
        if (i < 0 || i >= n_levels) return;
        int n = draft.*channels[i].field;
        switch (code) {
        case SB_LINELEFT: --n; break;
        case SB_LINERIGHT: ++n; break;
        case SB_PAGELEFT: n -= 10; break;
        case SB_PAGERIGHT: n += 10; break;
        case SB_LEFT: n = 0; break;
        case SB_RIGHT: n = 200; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: n = position; break;
        default: return;
        }
        SetDlgItemInt(w, percent + i, std::clamp(n, 0, 200), FALSE);
    }
    void choose_color(int i) {
        CHOOSECOLORW c{};
        c.lStructSize = sizeof(c);
        c.hwndOwner = w;
        c.rgbResult = rgb(draft.*paints[i].field);
        c.lpCustColors = custom;
        c.Flags = CC_FULLOPEN | CC_RGBINIT;
        if (!ChooseColorW(&c)) return;
        auto value = rgb(c.rgbResult); // COLORREF has the opposite byte order
        wchar_t label[12]{};
        std::swprintf(label, std::size(label), L"%06X", static_cast<unsigned>(value));
        SetDlgItemTextW(w, hex + i, label);
    }
    void choose_file(bool exporting) {
        if (exporting && !commit(true)) return;
        wchar_t filename[32768]{};
        OPENFILENAMEW f{};
        f.lStructSize = sizeof(f);
        f.hwndOwner = w;
        f.lpstrFilter = L"Switchyard scene look (*.sylook)\0*.sylook\0";
        f.lpstrDefExt = L"sylook";
        f.lpstrFile = filename;
        f.nMaxFile = DWORD(std::size(filename));
        f.Flags = OFN_NOCHANGEDIR | (exporting ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
        if (!(exporting ? GetSaveFileNameW(&f) : GetOpenFileNameW(&f))) return;
        std::string error;
        if (exporting) {
            if (!save_look(filename, draft, error)) report(w, error);
        } else {
            if (!load_look(filename, draft, error)) report(w, error);
            else bind();
        }
    }
    void command(int id, int code) {
        if (syncing) return;
        if (id == IDCANCEL) { EndDialog(w, IDCANCEL); return; }
        if (code == EN_CHANGE) { commit(false); return; }
        if (id == presets && code == CBN_SELCHANGE) {
            int index = int(SendDlgItemMessageW(w, presets, CB_GETCURSEL, 0, 0));
            if (index >= 0 && index < custom_preset) { draft = look_preset(static_cast<LookPreset>(index)); bind(); }
            return;
        }
        if (id == scenery && code == CBN_SELCHANGE) {
            int index = int(SendDlgItemMessageW(w, scenery, CB_GETCURSEL, 0, 0));
            if (index >= 0 && index < int(std::size(scenery_names))) {
                draft.style = static_cast<WorldStyle>(index);
                bind();
            }
            return;
        }
        if (code != BN_CLICKED) return;
        if (id == reset) { draft = original; bind(); }
        if (id == compare) repaint();
        if (id == import_file || id == export_file) choose_file(id == export_file);
        if (id >= swatch && id < swatch + n_colors) choose_color(id - swatch);
        if (id == IDOK && commit(true)) {
            std::string error;
            if (path.empty() || save_look(path, draft, error)) EndDialog(w, IDOK);
            else report(w, error);
        }
    }
};

INT_PTR CALLBACK editor_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(w, DWLP_USER, lp);
        auto* d = reinterpret_cast<Dialog*>(lp);
        d->w = w;
        d->initialize();
        return TRUE;
    }
    auto* d = reinterpret_cast<Dialog*>(GetWindowLongPtrW(w, DWLP_USER));
    if (!d) return FALSE;
    switch (msg) {
    case WM_COMMAND: d->command(LOWORD(wp), HIWORD(wp)); return TRUE;
    case WM_HSCROLL: d->scroll(reinterpret_cast<HWND>(lp), LOWORD(wp), HIWORD(wp)); return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        auto dc = BeginPaint(w, &ps);
        d->view.set_look(IsDlgButtonChecked(w, compare) == BST_CHECKED ? &d->original : &d->draft);
        d->view.draw(dc, preview, d->project, nullptr, {}, std::nullopt, 0, false, true);
        EndPaint(w, &ps);
        return TRUE;
    }
    case WM_DRAWITEM: {
        auto* draw = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
        if (!draw || draw->CtlID < swatch || draw->CtlID >= swatch + n_colors) return FALSE;
        auto c = rgb(d->draft.*paints[draw->CtlID - swatch].field);
        SetDCBrushColor(draw->hDC, c);
        FillRect(draw->hDC, &draw->rcItem, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        FrameRect(draw->hDC, &draw->rcItem, GetSysColorBrush(COLOR_BTNSHADOW));
        if (draw->itemState & ODS_FOCUS) DrawFocusRect(draw->hDC, &draw->rcItem);
        return TRUE;
    }
    case WM_CLOSE: EndDialog(w, IDCANCEL); return TRUE;
    }
    return FALSE;
}
} // namespace

bool edit_scene_look(HWND parent, SceneLook& look, const std::filesystem::path& path,
                     const Project* reference, const SpriteBank* sprites) {
    struct alignas(DWORD) Skin {
        DLGTEMPLATE dialog;
        WORD menu{}, cls{}, title{};
    } skin{};
    skin.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
    skin.dialog.cx = 440;
    skin.dialog.cy = 275;
    const auto fallback = reference ? Project{} : make_brinehook();
    Dialog editor{look, look, reference ? *reference : fallback, path};
    editor.view.set_sprites(sprites);
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &skin.dialog, parent, editor_proc,
                                reinterpret_cast<LPARAM>(&editor)) != IDOK) return false;
    look = editor.draft;
    return true;
}
} // namespace sy
