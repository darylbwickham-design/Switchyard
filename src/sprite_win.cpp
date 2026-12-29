#include "sprite_win.hpp"
#include <commdlg.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cwchar>
#include <optional>
#include <utility>

namespace sy {
namespace fs = std::filesystem;
namespace {
enum Id {
    actor = 410, load, reset, directions, frames, duration, pivot_x, pivot_y, tile_width,
    apply, rotate_left, rotate_right, playback, info
};
constexpr RECT panel{15, 58, 461, 351};
constexpr int pw = panel.right - panel.left, ph = panel.bottom - panel.top;
constexpr const wchar_t* labels[]{
    L"Direction rows", L"Animation columns", L"Ticks per frame", L"Pivot X", L"Pivot Y", L"Pixels per ground tile"
};

struct Workshop {
    SpriteBank draft;
    std::filesystem::path file;
    HWND w{};
    int role{}, row{}, tick{};
    bool playing{true};
    RECT preview{};
    std::optional<SpriteAtlas>& atlas() { return draft[role]; }
    void repaint() { InvalidateRect(w, &panel, FALSE); }
    void report(const std::string& s) {
        int length = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
        std::wstring text(length, 0);
        if (length) MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), text.data(), length);
        MessageBoxW(w, text.c_str(), L"Sprite workbench", MB_OK | MB_ICONWARNING);
    }
    void add(int id, const wchar_t* klass, const wchar_t* caption, int x, int y, int width, int height,
             DWORD style = 0, DWORD ex = 0) {
        auto c = CreateWindowExW(ex, klass, caption, WS_VISIBLE | WS_CHILD | style, x, y, width, height,
            w, reinterpret_cast<HMENU>(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
    }
    void button(int id, const wchar_t* caption, int x, int y, int width) {
        add(id, L"BUTTON", caption, x, y, width, 27, WS_TABSTOP | BS_PUSHBUTTON);
    }
    void field(int id, int n) { SetDlgItemTextW(w, id, std::to_wstring(n).c_str()); }
    void describe() {
        if (!atlas()) {
            SetDlgItemTextW(w, info, L"Using built-in artwork. Import a PNG with transparency or a bitmap.");
            return;
        }
        const auto& a = *atlas();
        auto s = std::to_wstring(a.width) + L" x " + std::to_wstring(a.height) +
            L" px per frame     /     Direction " + std::to_wstring(row + 1) + L" of " +
            std::to_wstring(a.recipe.directions) + L"     /     Click to set pivot";
        SetDlgItemTextW(w, info, s.c_str());
    }
    void bind() {
        const auto r = atlas() ? atlas()->recipe : SpriteRecipe{};
        field(directions, r.directions); field(frames, r.frames); field(duration, r.frame_ticks);
        field(pivot_x, r.pivot_x); field(pivot_y, r.pivot_y); field(tile_width, r.tile_width);
        for (auto id : {reset, apply, rotate_left, rotate_right, playback})
            EnableWindow(GetDlgItem(w, id), atlas().has_value());
        row = tick = 0;
        preview = {};
        describe();
        repaint();
    }
    void setup() {
        SetWindowTextW(w, L"Sprite workbench");
        RECT box{0, 0, 754, 458}, parent{};
        AdjustWindowRectEx(&box, DWORD(GetWindowLongPtrW(w, GWL_STYLE)), FALSE, DWORD(GetWindowLongPtrW(w, GWL_EXSTYLE)));
        if (!GetWindowRect(GetParent(w), &parent)) SystemParametersInfoW(SPI_GETWORKAREA, 0, &parent, 0);
        int width = box.right - box.left, height = box.bottom - box.top;
        SetWindowPos(w, nullptr, (parent.left + parent.right - width) / 2, (parent.top + parent.bottom - height) / 2,
                     width, height, SWP_NOZORDER);
        add(-1, L"STATIC", L"Actor role", 15, 19, 65, 20);
        add(actor, L"COMBOBOX", L"", 82, 14, 172, 274, CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL);
        for (int i = 0; i < int(actor_count); ++i) {
            auto name = sprite_role(static_cast<Actor>(i));
            std::wstring value(name.begin(), name.end());
            SendDlgItemMessageW(w, actor, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(value.c_str()));
        }
        SendDlgItemMessageW(w, actor, CB_SETCURSEL, role, 0);
        button(load, L"Import sheet...", 267, 12, 112);
        button(reset, L"Use built-in", 385, 12, 98);
        button(IDOK, L"Save and close", 519, 12, 122);
        button(IDCANCEL, L"Cancel", 649, 12, 91);
        for (int i = 0; i < 6; ++i) {
            int y = 63 + i * 36;
            add(-1, L"STATIC", labels[i], 479, y + 4, 155, 22);
            add(directions + i, L"EDIT", L"", 645, y, 95, 25, WS_TABSTOP | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE);
            SendDlgItemMessageW(w, directions + i, EM_SETLIMITTEXT, 5, 0);
        }
        button(apply, L"Apply layout", 479, 284, 261);
        add(-1, L"STATIC", L"Set the layout before import. Use -1 for automatic pivots. The gold cross marks the ground contact point.",
            479, 325, 260, 80);
        add(info, L"STATIC", L"", 15, 359, 447, 22);
        button(rotate_left, L"Previous facing", 15, 387, 137);
        button(rotate_right, L"Next facing", 164, 387, 142);
        button(playback, L"Pause", 318, 387, 143);
        add(-1, L"STATIC", L"Rows start at east and turn clockwise. Use 1, 4, 8, 16 or 32 rows. Frames run left to right at 20 ticks per second.",
            15, 428, 724, 22);
        bind();
        SetTimer(w, 1, 1000 / ticks_per_second, nullptr);
    }
    std::optional<SpriteRecipe> recipe() {
        SpriteRecipe r;
        int id = directions;
        for (auto* v : {&r.directions, &r.frames, &r.frame_ticks, &r.pivot_x, &r.pivot_y, &r.tile_width}) {
            BOOL ok{};
            *v = static_cast<int>(GetDlgItemInt(w, id++, &ok, TRUE));
            if (!ok) { report("Use whole numbers for all layout fields."); return {}; }
        }
        return r;
    }
    bool update() {
        if (!atlas()) return true;
        auto r = recipe();
        if (!r) return false;
        auto& a = *atlas();
        const auto& old = a.recipe;
        if (old == *r) return true;
        // Reverse the frame packing, so even a reopened bank can be sliced
        // again without keeping any machine-specific link to the original file.
        int width = a.width * old.frames, height = a.height * old.directions;
        std::vector<std::uint32_t> source(a.pixels.size());
        auto first = a.pixels.begin();
        for (int i = 0; i < old.directions; ++i) for (int j = 0; j < old.frames; ++j)
            for (int y = 0; y < a.height; ++y) {
                auto dest = source.begin() + (i * a.height + y) * width + j * a.width;
                std::copy_n(first, a.width, dest);
                first += a.width;
            }
        std::string error;
        if (!bake_sprite(source, width, height, *r, a, error)) { report(error); return false; }
        bind();
        return true;
    }
    void browse() {
        auto r = recipe();
        if (!r) return;
        wchar_t path[32768]{};
        OPENFILENAMEW dialog{};
        dialog.lStructSize = sizeof(dialog);
        dialog.hwndOwner = w;
        dialog.lpstrFile = path;
        dialog.nMaxFile = DWORD(std::size(path));
        dialog.lpstrFilter = L"Sprite sheets (*.png, *.bmp)\0*.png;*.bmp\0";
        dialog.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetOpenFileNameW(&dialog)) return;
        SpriteAtlas a;
        std::string error;
        if (!import_sprite(path, *r, a, error)) { report(error); return; }
        atlas() = std::move(a);
        bind();
    }
    void paint(HDC dc) {
        std::vector<std::uint32_t> image(pw * ph);
        for (int y = 0; y < ph; ++y) for (int x = 0; x < pw; ++x)
            image[y * pw + x] = (x / 12 + y / 12) % 2 ? 0x1b2e39 : 0x223a49;
        if (atlas()) {
            const auto& a = *atlas();
            auto frame = sprite_frame(a, 0, tick);
            const double scale = std::min(double(pw - 32) / a.width, double(ph - 32) / a.height);
            const int sx = std::max(1, int(std::round(a.width * scale)));
            const int sy = std::max(1, int(std::round(a.height * scale)));
            const int left = (pw - sx) / 2, top = (ph - sy) / 2;
            preview = {panel.left + left, panel.top + top, panel.left + left + sx, panel.top + top + sy};
            auto* pixels = frame.pixels.data() + std::size_t(row) * a.recipe.frames * a.width * a.height;
            for (int y = 0; y < sy; ++y) for (int x = 0; x < sx; ++x) {
                auto c = pixels[(y * a.height / sy) * a.width + x * a.width / sx];
                auto& dst = image[(y + top) * pw + x + left];
                auto alpha = c >> 24;
                auto blend = [&](int shift) {
                    auto v = ((c >> shift) & 255) * alpha + ((dst >> shift) & 255) * (255 - alpha);
                    return (v / 255) << shift;
                };
                dst = blend(16) | blend(8) | blend(0);
            }
            int x = left + (a.recipe.pivot_x * 2 + 1) * sx / (2 * a.width);
            int y = top + (a.recipe.pivot_y * 2 + 1) * sy / (2 * a.height);
            for (int i = -11; i <= 11; ++i) {
                image[y * pw + x + i] = 0xffc960;
                image[(y + i) * pw + x] = 0xffc960;
            }
        }
        BITMAPINFO bitmap{};
        auto& h = bitmap.bmiHeader;
        h.biSize = sizeof(h);
        h.biWidth = pw;
        h.biHeight = -ph;
        h.biPlanes = 1;
        h.biBitCount = 32;
        h.biCompression = BI_RGB;
        SetDIBitsToDevice(dc, panel.left, panel.top, pw, ph, 0, 0, 0, ph, image.data(), &bitmap, DIB_RGB_COLORS);
    }
    void set_pivot(POINT p) {
        if (!atlas() || !PtInRect(&preview, p)) return;
        auto& a = *atlas();
        a.recipe.pivot_x = (p.x - preview.left) * a.width / (preview.right - preview.left);
        a.recipe.pivot_y = (p.y - preview.top) * a.height / (preview.bottom - preview.top);
        field(pivot_x, a.recipe.pivot_x);
        field(pivot_y, a.recipe.pivot_y);
        repaint();
    }
    void command(int id, int code) {
        switch (id) {
        case IDCANCEL: EndDialog(w, IDCANCEL); break;
        case IDOK: {
            if (!update()) return;
            std::string error;
            if (!validate_sprites(draft, error) || (!file.empty() && !save_sprites(file, draft, error))) report(error);
            else EndDialog(w, IDOK);
            break;
        }
        case actor:
            if (code == CBN_SELCHANGE) {
                int n = int(SendDlgItemMessageW(w, actor, CB_GETCURSEL, 0, 0));
                if (n < 0 || n >= int(actor_count) || !update()) {
                    SendDlgItemMessageW(w, actor, CB_SETCURSEL, role, 0);
                    return;
                }
                role = n;
                bind();
            }
            break;
        case load: browse(); break;
        case apply: update(); break;
        case reset: atlas().reset(); bind(); break;
        case rotate_left: case rotate_right:
            if (atlas()) {
                int n = atlas()->recipe.directions;
                row = (row + (id == rotate_left ? -1 : 1) + n) % n;
                describe();
                repaint();
            }
            break;
        case playback:
            playing = !playing;
            SetDlgItemTextW(w, playback, playing ? L"Pause" : L"Animate");
            break;
        }
    }
};
INT_PTR CALLBACK procedure(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_INITDIALOG) {
        SetWindowLongPtrW(w, DWLP_USER, lp);
        auto* editor = reinterpret_cast<Workshop*>(lp);
        editor->w = w;
        editor->setup();
        return TRUE;
    }
    auto* e = reinterpret_cast<Workshop*>(GetWindowLongPtrW(w, DWLP_USER));
    if (!e) return FALSE;
    switch (msg) {
    case WM_COMMAND: e->command(LOWORD(wp), HIWORD(wp)); return TRUE;
    case WM_LBUTTONDOWN: e->set_pivot({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}); return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        e->paint(BeginPaint(w, &ps));
        EndPaint(w, &ps);
        return TRUE;
    }
    case WM_TIMER:
        if (e->playing && e->atlas() && e->atlas()->recipe.frames > 1) {
            const auto& r = e->atlas()->recipe;
            e->tick = (e->tick + 1) % (r.frames * r.frame_ticks);
            if (!(e->tick % r.frame_ticks)) e->repaint();
        }
        return TRUE;
    case WM_CLOSE: EndDialog(w, IDCANCEL); return TRUE;
    }
    return FALSE;
}
} // namespace

bool edit_sprites(HWND parent, SpriteBank& bank, const fs::path& file) {
    struct alignas(DWORD) Template {
        DLGTEMPLATE dialog;
        WORD menu{}, class_name{}, title{};
    } skin{};
    skin.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
    skin.dialog.cx = 380;
    skin.dialog.cy = 245;
    Workshop editor{bank, file};
    if (DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &skin.dialog, parent, procedure,
                                reinterpret_cast<LPARAM>(&editor)) != IDOK) return false;
    bank = std::move(editor.draft);
    return true;
}
} // namespace sy
