#include "campaign_win.hpp"
#include "content.hpp"
#include "rule_workbench.hpp"
#include "rules_win.hpp"
#include "sample.hpp"

#include <commdlg.h>
#include <algorithm>
#include <charconv>
#include <fstream>
#include <optional>
#include <sstream>
#include <utility>

namespace sy {
namespace fs = std::filesystem;
namespace {
enum Id {
    make_new = 810, open_source, save_source, save_as, verify, play_all, play_selected,
    publish, campaign_title, campaign_id, entry, menu_file, browse_menu, clear_menu,
    mission_list, add_current, import_map, move_up, move_down, duplicate, remove_mission, auto_link,
    plugin_list, add_plugin, remove_plugin, mission_id, mission_title, player_id, briefing,
    project_file, browse_project, rule_file, browse_rules, edit_rules, clear_rules, binding_file,
    browse_bindings, edit_bindings, clear_bindings, win_route, loss_route, apply_edit, preview, status
};
const wchar_t campaign_filter[] = L"Switchyard campaigns (*.sycampaign)\0*.sycampaign\0";
const wchar_t project_filter[] = L"Switchyard maps (*.syd)\0*.syd\0";
const wchar_t rules_filter[] = L"Mission rules (*.syrules)\0*.syrules\0";
const wchar_t bindings_filter[] = L"World bindings (*.sybind)\0*.sybind\0";
const wchar_t menu_filter[] = L"Game menus (*.symenu)\0*.symenu\0";
const wchar_t plugin_filter[] = L"Native rule providers (*.dll)\0*.dll\0";

std::wstring wide(std::string_view bytes) {
    int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), int(bytes.size()), nullptr, 0);
    std::wstring text(n, 0);
    if (n) MultiByteToWideChar(CP_UTF8, 0, bytes.data(), int(bytes.size()), text.data(), n);
    return text;
}
std::string utf8(std::wstring_view text) {
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string bytes(n, 0);
    if (n) WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), int(text.size()), bytes.data(), n, nullptr, nullptr);
    return bytes;
}
std::wstring lines(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (char c : text) {
        if (c == '\n' && (result.empty() || result.back() != '\r')) result += '\r';
        result += c;
    }
    return wide(result);
}
std::wstring value(HWND w, int id) {
    const auto field = GetDlgItem(w, id);
    std::wstring s(std::size_t(GetWindowTextLengthW(field)) + 1, L'\0');
    s.resize(std::size_t(GetWindowTextW(field, s.data(), int(s.size()))));
    return s;
}
void set(HWND w, int id, const std::wstring& text) { SetDlgItemTextW(w, id, text.c_str()); }
void note(HWND w, const std::wstring& message) { MessageBoxW(w, message.c_str(), L"Campaign designer", MB_ICONWARNING | MB_OK); }
void size_dialog(HWND w, int width, int height) {
    RECT rect{0, 0, width, height}, owner{};
    AdjustWindowRectEx(&rect, DWORD(GetWindowLongPtrW(w, GWL_STYLE)), FALSE, DWORD(GetWindowLongPtrW(w, GWL_EXSTYLE)));
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(GetParent(w), MONITOR_DEFAULTTONEAREST), &mi);
    if (!GetWindowRect(GetParent(w), &owner)) owner = mi.rcWork;
    auto x = rect.right - rect.left, y = rect.bottom - rect.top;
    auto cx = std::clamp((owner.left + owner.right - x) / 2, mi.rcWork.left, std::max(mi.rcWork.left, mi.rcWork.right - x));
    auto cy = std::clamp((owner.top + owner.bottom - y) / 2, mi.rcWork.top, std::max(mi.rcWork.top, mi.rcWork.bottom - y));
    SetWindowPos(w, nullptr, cx, cy, x, y, SWP_NOZORDER);
}
INT_PTR modal(HWND parent, DLGPROC proc, void* context) {
    struct alignas(DWORD) Skin {
        DLGTEMPLATE dialog;
        WORD menu{}, cls{}, title{};
    } skin{};
    skin.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
    skin.dialog.cx = 450;
    skin.dialog.cy = 275;
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &skin.dialog, parent, proc,
                                   reinterpret_cast<LPARAM>(context));
}
HWND control(HWND w, int id, const wchar_t* type, const wchar_t* caption, int x, int y,
             int width, int height, DWORD style = 0, DWORD extra = 0) {
    auto c = CreateWindowExW(extra, type, caption, WS_VISIBLE | WS_CHILD | style, x, y, width, height, w,
        reinterpret_cast<HMENU>(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
    return c;
}
void label(HWND w, const wchar_t* text, int x, int y, int width, int height = 19) {
    control(w, -1, L"STATIC", text, x, y, width, height, SS_NOPREFIX);
}
void button(HWND w, int id, const wchar_t* text, int x, int y, int width) {
    control(w, id, L"BUTTON", text, x, y, width, 27, WS_TABSTOP | BS_PUSHBUTTON);
}
void field(HWND w, int id, int x, int y, int width, int limit, int height = 24, bool readonly = false) {
    DWORD style = WS_TABSTOP | (height == 24 ? ES_AUTOHSCROLL :
        ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | WS_VSCROLL);
    auto edit = control(w, id, L"EDIT", L"", x, y, width, height, style | (readonly ? ES_READONLY : 0), WS_EX_CLIENTEDGE);
    SendMessageW(edit, EM_SETLIMITTEXT, limit, 0);
}
void combo(HWND w, int id, int x, int y, int width) {
    control(w, id, L"COMBOBOX", L"", x, y, width, 277, WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL);
}
void list(HWND w, int id, int x, int y, int width, int height) {
    auto c = control(w, id, L"LISTBOX", L"", x, y, width, height,
        LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_TABSTOP | WS_VSCROLL | WS_HSCROLL, WS_EX_CLIENTEDGE);
    SendMessageW(c, LB_SETHORIZONTALEXTENT, 660, 0);
}
std::optional<fs::path> browse(HWND w, const wchar_t* title, const wchar_t* filter, const fs::path& initial,
                               bool save = false) {
    std::wstring filename(32768, L'\0');
    if (save) {
        auto s = initial.filename().wstring();
        if (s.empty()) s = L"campaign.sycampaign";
        if (s.size() < filename.size()) std::copy(s.begin(), s.end(), filename.begin());
    }
    auto folder = initial.parent_path().wstring();
    OPENFILENAMEW d{};
    d.lStructSize = sizeof(d);
    d.hwndOwner = w;
    d.lpstrTitle = title;
    d.lpstrFilter = filter;
    d.lpstrInitialDir = folder.empty() ? nullptr : folder.c_str();
    d.lpstrDefExt = save ? (filter == bindings_filter ? L"sybind" : L"sycampaign") : nullptr;
    d.lpstrFile = filename.data();
    d.nMaxFile = DWORD(filename.size());
    d.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    if (save ? GetSaveFileNameW(&d) : GetOpenFileNameW(&d)) return fs::path(filename.c_str());
    return {};
}

std::wstring display(const CampaignMission& m) { return wide(m.id) + L"   ·   " + wide(m.title); }
std::wstring route_name(const Campaign& c, const std::string& id) {
    if (id.empty()) return L"End campaign";
    for (const auto& m : c.missions) if (m.id == id) return wide(m.title);
    return L"Missing mission " + wide(id);
}
bool valid_id(std::string_view s) {
    return !s.empty() && s != "." && s != ".." && s.size() <= 64 && std::all_of(s.begin(), s.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
               c == '.' || c == '-' || c == '_';
    });
}
std::string generated_id(const Campaign& campaign) {
    for (int i = 1; ; ++i) {
        auto id = "mission_" + std::to_string(i);
        if (std::none_of(campaign.missions.begin(), campaign.missions.end(), [&](auto& m) { return m.id == id; }))
            return id;
    }
}
void replace_links(Campaign& campaign, const std::string& from, const std::string& to) {
    if (from.empty() || from == to) return;
    if (campaign.entry == from) campaign.entry = to;
    for (auto& m : campaign.missions) {
        if (m.on_win == from) m.on_win = to;
        if (m.on_loss == from) m.on_loss = to;
    }
}
fs::path relative_if_local(const fs::path& path, const fs::path& base) {
    if (path.empty() || base.empty()) return path;
    auto part = path.lexically_relative(base);
    if (part.empty() || *part.begin() == L"..") return path;
    return part;
}
void rebase(Campaign& campaign, const fs::path& before, const fs::path& after) {
    // Save As changes the base directory, not the files referenced by the campaign.
    auto rewrite = [&](fs::path& path) {
        if (path.empty()) return;
        auto absolute = path.is_absolute() ? path : before / path;
        path = relative_if_local(absolute.lexically_normal(), after);
    };
    rewrite(campaign.menu);
    for (auto& dll : campaign.plugins) rewrite(dll);
    for (auto& m : campaign.missions) {
        rewrite(m.project);
        rewrite(m.rules);
        rewrite(m.bindings);
    }
}

struct Brief {
    const Campaign& campaign;
    const CampaignMission& mission;
    std::string_view heading;
    bool preview_only{};
};
INT_PTR CALLBACK brief_proc(HWND w, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_INITDIALOG) {
        auto& b = *reinterpret_cast<const Brief*>(lp);
        const auto& mission = b.mission;
        SetWindowTextW(w, wide(b.campaign.title).c_str());
        size_dialog(w, 583, 363);
        auto heading = b.heading.empty() ? L"Mission briefing" : wide(b.heading);
        label(w, heading.c_str(), 18, 16, 546, 32);
        label(w, display(mission).c_str(), 18, 51, 546, 25);
        field(w, briefing, 18, 81, 546, 8192, 172, true);
        set(w, briefing, mission.briefing.empty() ? L"No briefing supplied." : lines(mission.briefing));
        label(w, (L"Victory   " + route_name(b.campaign, mission.on_win)).c_str(), 19, 267, 535);
        label(w, (L"Defeat    " + route_name(b.campaign, mission.on_loss)).c_str(), 19, 291, 535);
        if (!b.preview_only) button(w, IDOK, L"Play mission", 330, 320, 124);
        button(w, IDCANCEL, b.preview_only ? L"Close preview" : L"Back", 464, 320, 100);
        if (b.preview_only) return TRUE;
        SetFocus(GetDlgItem(w, IDOK));
        return FALSE;
    }
    if (message == WM_COMMAND && (LOWORD(wp) == IDOK || LOWORD(wp) == IDCANCEL)) {
        EndDialog(w, LOWORD(wp)); return TRUE;
    }
    if (message == WM_CLOSE) { EndDialog(w, IDCANCEL); return TRUE; }
    return FALSE;
}

std::wstring route_summary(const Campaign& c) {
    if (c.missions.empty()) return L"Add the current saved map or import a .syd file to create the first mission.";
    std::vector<std::string> reached{c.entry};
    for (std::size_t i = 0; i < reached.size(); ++i) {
        for (const auto& mission : c.missions) if (mission.id == reached[i]) {
            for (const auto* link : {&mission.on_win, &mission.on_loss})
                if (!link->empty() && std::find(reached.begin(), reached.end(), *link) == reached.end())
                    reached.push_back(*link);
        }
    }
    std::wstring summary = std::to_wstring(c.missions.size()) + L" missions. Start at " + wide(c.entry) + L".";
    std::wstring missed;
    bool terminal = false;
    for (const auto& m : c.missions) {
        if (std::find(reached.begin(), reached.end(), m.id) == reached.end()) {
            if (!missed.empty()) missed += L", ";
            missed += wide(m.id);
        } else if (m.on_win.empty() || m.on_loss.empty()) terminal = true;
    }
    if (!missed.empty()) summary += L" Unreachable missions: " + missed + L".";
    if (!terminal) summary += L" All reachable routes loop. Choose End campaign on an outcome to allow a finish.";
    return summary;
}

// A valid draft can still be incomplete. Point back to the author's rule IDs
// without blocking intermediate saves or running third-party predicates.
std::wstring binding_warnings(const rules::Program& program, const rules::WorldBindings& links) {
    std::wstring result;
    auto warn = [&](const std::wstring& issue) {
        if (result.size() < 1400 && result.find(issue) == result.npos) result += issue + L"\r\n";
    };
    for (const auto& [id, mask] : links.feed_masks)
        if (mask == 7) warn(L"Signal " + std::to_wstring(id.value) + L" requires three feeds. Only two can run together.");
    for (const auto& rule : program.milestones) {
        for (const auto& condition : rule.all) {
            if (const auto* test = std::get_if<rules::Destroyed>(&condition)) {
                if (!links.entities.contains(test->entity))
                    warn(L"Link entity " + std::to_wstring(test->entity.value) + L" to the unit whose destruction you want to track.");
            }
            if (const auto* test = std::get_if<rules::Occupancy>(&condition)) {
                if (!links.regions.contains(test->region))
                    warn(L"Add cells to region " + std::to_wstring(test->region.value) + L" to count units in it.");
                if (test->op == rules::Compare::at_least && test->count > 0 &&
                    std::none_of(links.players.begin(), links.players.end(), [&](const auto& p) { return p.second == test->player; }))
                    warn(L"Assign units to player " + std::to_wstring(test->player.value) + L" for occupancy checks.");
            }
        }
    }
    return result;
}

// An empty destination checks the working text without touching the original.
// Stage next to the destination for an atomic replacement after validation.
bool check_bindings(const fs::path& destination, const rules::Program& program, const Project& project,
                    const std::string& source, std::string& error, std::wstring* warnings = nullptr) {
    std::error_code ec;
    auto parent = destination.empty() ? fs::temp_directory_path(ec) : destination.parent_path();
    if (ec) { error = "Cannot find a temporary directory for validation."; return false; }
    fs::path folder;
    for (int i = 0; i < 32; ++i) {
        auto path = parent / (L".sybind-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(i));
        if (fs::create_directory(path, ec)) { folder = path; break; }
        if (ec) break;
    }
    if (folder.empty()) { error = "Cannot create a validation file. Choose a writable folder."; return false; }
    struct Staging {
        fs::path path;
        ~Staging() {
            std::error_code ignored;
            fs::remove(path, ignored);
            fs::remove(path.parent_path(), ignored);
        }
    } stage{folder / "draft.sybind"};
    std::ofstream out(stage.path, std::ios::binary);
    out << source;
    out.close();
    if (!out) { error = "Could not write the validation file."; return false; }
    rules::WorldBindings checked;
    if (!rules::load_bindings_file(stage.path, program, project, checked, error)) return false;
    if (warnings) *warnings = binding_warnings(program, checked);
    if (!destination.empty()) {
        fs::rename(stage.path, destination, ec);
        if (ec) { error = "Cannot replace this file. Close other copies or choose a different name."; return false; }
    }
    return true;
}

std::string binding_text(const fs::path& path) {
    if (path.empty() || !fs::exists(path)) return "SWITCHYARD-BINDINGS 1\n";
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    std::streamoff length = in.tellg();
    if (length < 0 || length > 1024 * 1024) throw std::runtime_error("Choose a readable .sybind file up to 1 MiB.");
    if (!length) return "SWITCHYARD-BINDINGS 1\n";
    std::string text(std::size_t(length), '\0');
    in.seekg(0);
    if (!in.read(text.data(), length) || text.find('\0') != text.npos)
        throw std::runtime_error("Could not read this file as text.");
    if (text.starts_with("\xef\xbb\xbf")) text.erase(0, 3);
    if (utf8(wide(text)) != text) throw std::runtime_error("Choose a UTF-8 bindings file.");
    return text;
}

// Use a single native edit operation so authors can undo a form change.
struct BindingEdit {
    std::size_t start, end;
    std::wstring replacement;
};
BindingEdit binding_edit(const std::wstring& text, const std::wstring& kind, unsigned id,
                         unsigned target, unsigned y = 0) {
    std::wstring line = kind + L" " + std::to_wstring(id) + L" " + std::to_wstring(target);
    if (kind == L"cell") line += L" " + std::to_wstring(y);
    std::size_t start = 0;
    while (start < text.size()) {
        auto end = text.find(L'\n', start);
        if (end == text.npos) end = text.size();
        auto stop = end - (end > start && text[end - 1] == L'\r' ? 1 : 0);
        std::wistringstream row(text.substr(start, stop - start));
        std::wstring key;
        unsigned old_id{}, x0{}, y0{};
        if ((row >> key >> old_id) && key == kind && old_id == id &&
            (kind != L"cell" || ((row >> x0 >> y0) && x0 == target && y0 == y)))
            return {start, stop, line};
        start = end + 1;
    }
    if (!text.empty() && text.back() != L'\n') line = L"\r\n" + line;
    return {text.size(), text.size(), line + L"\r\n"};
}

struct BindingForm {
    static constexpr int overview_size = 282;
    static constexpr int detail_width = 196, detail_height = 158;
    static_assert(overview_size >= max_map_size, "Every map cell needs at least one overview pixel.");
    enum Control {
        source = 1250, signal, mask, actor, entity, player, region, x, y, add_feed, add_entity,
        add_unit, add_owner, add_cell, map, detail, report, validate, write_file, undo
    };
    const Project& project;
    const rules::Program& program;
    fs::path path;
    std::string original;
    HWND w{};
    std::optional<unsigned> cached_region;
    std::vector<Cell> marked;

    unsigned chosen(int id) const {
        auto index = SendDlgItemMessageW(w, id, CB_GETCURSEL, 0, 0);
        if (index == CB_ERR) return 0;
        return unsigned(SendDlgItemMessageW(w, id, CB_GETITEMDATA, index, 0));
    }
    void option(int id, unsigned number, const std::wstring& suffix = {}) {
        auto name = std::to_wstring(number) + suffix;
        auto index = SendDlgItemMessageW(w, id, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name.c_str()));
        SendDlgItemMessageW(w, id, CB_SETITEMDATA, index, number);
        if (!index) SendDlgItemMessageW(w, id, CB_SETCURSEL, 0, 0);
    }
    std::string bytes() const {
        auto text = utf8(value(w, source));
        std::erase(text, '\r');
        return text;
    }
    void setup() {
        size_dialog(w, 852, 639);
        SetWindowTextW(w, (L"Mission bindings    /    " + path.wstring()).c_str());
        label(w, L"EDITABLE SOURCE    /    Remove a line to unlink it", 14, 13, 319);
        field(w, source, 14, 37, 310, 2 * 1024 * 1024, 510);
        SendDlgItemMessageW(w, source, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(ANSI_FIXED_FONT)), TRUE);
        set(w, source, lines(original));
        label(w, L"Rule signal", 345, 13, 115);
        label(w, L"Required power feeds", 469, 13, 191);
        combo(w, signal, 345, 37, 114);
        combo(w, mask, 469, 37, 220);
        for (const auto& s : program.signals) option(signal, s.first.value);
        const wchar_t* masks[]{L"Gantry", L"Pump", L"Gantry + pump", L"Sentry", L"Gantry + sentry",
                               L"Pump + sentry", L"All three (never powered)"};
        for (unsigned i = 0; i < 7; ++i) option(mask, i + 1, std::wstring(L"    ") + masks[i]);
        button(w, add_feed, L"Bind signal", 698, 34, 140);
        auto caption = L"Map unit    /    " + std::to_wstring(project.width) + L" × " +
                       std::to_wstring(project.height) + L" cells    /    Amber units, teal region";
        label(w, caption.c_str(), 345, 73, 490);
        combo(w, actor, 345, 93, 493);
        auto unit = [&](unsigned id, Actor kind, Cell cell, std::wstring suffix) {
            option(actor, id, std::wstring(L"    ") + actor_name(kind) + L"    (" + std::to_wstring(cell.x) +
                   L", " + std::to_wstring(cell.y) + L")" + suffix);
        };
        for (const auto& p : project.placements) unit(p.id, p.kind, p.cell, {});
        for (std::size_t i = 0; i < project.waves.size(); ++i) {
            const auto& wave = project.waves[i];
            unit(wave_id(project, i), wave.kind, wave.entry, wave.at_tick == -1
                ? L"    Trigger only" : L"    Wave at tick " + std::to_wstring(wave.at_tick));
        }
        label(w, L"Rule entity", 345, 133, 116);
        label(w, L"Player", 345, 166, 116);
        label(w, L"Region", 345, 199, 116);
        combo(w, entity, 469, 129, 110);
        combo(w, player, 469, 162, 110);
        combo(w, region, 469, 195, 110);
        for (auto key : program.entities) option(entity, key.value);
        for (auto key : program.players) option(player, key.value);
        for (auto key : program.regions) option(region, key.value);
        button(w, add_entity, L"Track destruction of this unit", 589, 126, 249);
        button(w, add_unit, L"Assign unit to player", 589, 159, 249);
        button(w, add_owner, L"Use unit's player as region owner", 589, 192, 249);
        label(w, L"Cell X", 345, 234, 45);
        field(w, x, 394, 228, 57, 3);
        label(w, L"Cell Y", 469, 234, 45);
        field(w, y, 520, 228, 59, 3);
        button(w, add_cell, L"Add cell to selected region", 589, 226, 249);
        set(w, x, L"0");
        set(w, y, L"0");
        control(w, map, L"STATIC", L"", 345, 265, overview_size, overview_size, SS_OWNERDRAW | SS_NOTIFY);
        control(w, detail, L"STATIC", L"", 642, 265, detail_width, detail_height, SS_OWNERDRAW | SS_NOTIFY);
        label(w, L"Click the map at left, then use the close-up above to refine the cell. "
                 L"Click an amber unit to select it.\r\n\r\n"
                 L"Assign the unit to a player before using it as a region owner.", 642, 431, 196, 116);
        field(w, report, 14, 557, 824, 8192, 36, true);
        set(w, report, L"Check validates the links against the saved map and rules. Empty lists mean the rules declare no matching IDs.");
        button(w, undo, L"Undo", 14, 599, 85);
        button(w, validate, L"Check", 469, 599, 90);
        button(w, write_file, L"Save and link...", 569, 599, 161);
        button(w, IDCANCEL, L"Cancel", 740, 599, 98);
        auto enable = [&](int id, bool active) { EnableWindow(GetDlgItem(w, id), active); };
        enable(add_feed, chosen(signal) != 0);
        enable(add_entity, chosen(actor) && chosen(entity));
        enable(add_unit, chosen(actor) && chosen(player));
        enable(add_owner, chosen(actor) && chosen(player) && chosen(region));
        enable(add_cell, chosen(region) != 0);
    }
    struct Grid {
        int left, top, stride, cols, rows;
        Cell origin;
        // The overview fits the complete map at a minimum of one pixel per
        // cell. The detail view follows the selected cell and clamps at edges.
        static constexpr Grid fit(int width, int height, int pixels_x, int pixels_y,
                                  bool magnified, Cell selected) {
            const int cols = magnified ? std::min(width, 15) : width;
            const int rows = magnified ? std::min(height, 11) : height;
            const int stride = std::max(1, std::min(pixels_x / cols, pixels_y / rows));
            return {(pixels_x - cols * stride) / 2, (pixels_y - rows * stride) / 2,
                    stride, cols, rows, {std::clamp(selected.x - cols / 2, 0, width - cols),
                                         std::clamp(selected.y - rows / 2, 0, height - rows)}};
        }
        constexpr bool contains(Cell c) const {
            return c.x >= origin.x && c.x < origin.x + cols && c.y >= origin.y && c.y < origin.y + rows;
        }
        constexpr RECT rect(Cell c) const {
            int l = left + stride * (c.x - origin.x), t = top + stride * (c.y - origin.y);
            return {l, t, l + stride, t + stride};
        }
        constexpr Cell at(POINT p) const {
            if (p.x < left || p.y < top || p.x >= left + cols * stride || p.y >= top + rows * stride)
                return {-1, -1};
            return {origin.x + (p.x - left) / stride, origin.y + (p.y - top) / stride};
        }
    };
    Grid grid(int control_id) const {
        RECT r{};
        GetClientRect(GetDlgItem(w, control_id), &r);
        return Grid::fit(project.width, project.height, int(r.right), int(r.bottom),
                         control_id == detail, coords());
    }
    Cell coords() const {
        auto number = [&](int id) {
            BOOL ok = FALSE;
            auto v = GetDlgItemInt(w, id, &ok, FALSE);
            if (!ok || std::to_wstring(v) != value(w, id)) return -1;
            return int(v);
        };
        return {number(x), number(y)};
    }
    void read_region() {
        const auto current = chosen(region);
        if (cached_region == current) return;
        cached_region = current;
        marked.clear();
        if (!current) return;
        std::istringstream rows(bytes());
        std::string line;
        while (std::getline(rows, line)) {
            if (line.size() > 256) continue;
            std::istringstream row(line);
            std::string key;
            unsigned id{};
            Cell c;
            if ((row >> key >> id >> c.x >> c.y) && key == "cell" && id == current && project.contains(c))
                marked.push_back(c);
        }
    }
    void draw(const DRAWITEMSTRUCT& item) {
        auto g = grid(int(item.CtlID));
        auto dc = item.hDC;
        auto brush = reinterpret_cast<HBRUSH>(GetStockObject(DC_BRUSH));
        auto previous = GetDCBrushColor(dc);
        auto fill = [&](RECT r, COLORREF color) {
            SetDCBrushColor(dc, color);
            FillRect(dc, &r, brush);
        };
        fill(item.rcItem, RGB(22,29,34));
        constexpr COLORREF palette[] = {RGB(102,87,71), RGB(133,134,130), RGB(61,66,72),
                                        RGB(37,80,121), RGB(115,121,118), RGB(65,93,73)};
        // A large map has 65,536 cells. Paint it with one bitmap transfer
        // instead of a separate GDI call per tile, unit and region marker.
        std::vector<DWORD> pixels;
        if (g.stride <= 6) pixels.resize(std::size_t(g.cols) * g.rows);
        auto paint = [&](Cell c, COLORREF color, bool unit = false) {
            if (!g.contains(c)) return;
            if (!pixels.empty()) {
                auto i = std::size_t(c.y - g.origin.y) * g.cols + (c.x - g.origin.x);
                pixels[i] = RGB(GetBValue(color), GetGValue(color), GetRValue(color));
                return;
            }
            auto r = g.rect(c);
            if (unit) InflateRect(&r, -1, -1);
            else { --r.right; --r.bottom; }
            fill(r, color);
        };
        for (int v = 0; v < g.rows; ++v) for (int u = 0; u < g.cols; ++u) {
            Cell c{g.origin.x + u, g.origin.y + v};
            paint(c, palette[std::size_t(project.terrain[project.index(c)].tile)]);
        }
        read_region();
        for (const auto c : marked) paint(c, RGB(37,179,152));
        auto selected = chosen(actor);
        for (const auto& p : project.placements)
            paint(p.cell, selected == p.id ? RGB(255,255,204) : RGB(255,171,40), true);
        if (!pixels.empty()) {
            BITMAPINFO bitmap{};
            auto& h = bitmap.bmiHeader;
            h.biSize = sizeof(h);
            h.biWidth = g.cols;
            h.biHeight = -g.rows;
            h.biPlanes = 1;
            h.biBitCount = 32;
            h.biCompression = BI_RGB;
            auto mode = SetStretchBltMode(dc, COLORONCOLOR);
            StretchDIBits(dc, g.left, g.top, g.cols * g.stride, g.rows * g.stride,
                          0, 0, g.cols, g.rows, pixels.data(), &bitmap, DIB_RGB_COLORS, SRCCOPY);
            SetStretchBltMode(dc, mode);
        }
        Cell at = coords();
        if (g.contains(at)) {
            auto r = g.rect(at);
            if (g.stride <= 4) {
                auto focus = grid(detail);
                auto a = g.rect(focus.origin);
                auto b = g.rect({focus.origin.x + focus.cols - 1, focus.origin.y + focus.rows - 1});
                RECT area{a.left - 1, a.top - 1, b.right + 1, b.bottom + 1};
                SetDCBrushColor(dc, RGB(185,216,223));
                FrameRect(dc, &area, brush);
            }
            SetDCBrushColor(dc, RGB(255,255,255));
            FrameRect(dc, &r, brush);
        }
        SetDCBrushColor(dc, previous);
    }
    void redraw() const {
        for (int id : {map, detail})
            if (auto child = GetDlgItem(w, id)) InvalidateRect(child, nullptr, FALSE);
    }
    void pick_cell(int control_id) {
        auto pos = GetMessagePos();
        POINT cursor{short(LOWORD(pos)), short(HIWORD(pos))};
        ScreenToClient(GetDlgItem(w, control_id), &cursor);
        auto c = grid(control_id).at(cursor);
        if (!project.contains(c)) return;
        set(w, x, std::to_wstring(c.x));
        set(w, y, std::to_wstring(c.y));
        for (std::size_t i = 0; i < project.placements.size(); ++i)
            if (project.placements[i].cell == c)
                SendDlgItemMessageW(w, actor, CB_SETCURSEL, i, 0);
        redraw();
    }
    void link(const std::wstring& kind, unsigned id, unsigned target, unsigned v = 0) {
        const auto before = value(w, source);
        const auto change = binding_edit(before, kind, id, target, v);
        if (before.size() - (change.end - change.start) + change.replacement.size() > 2 * 1024 * 1024) {
            note(w, L"Source is too large. Remove unused links before adding another.");
            return;
        }
        auto edit = GetDlgItem(w, source);
        SendMessageW(edit, EM_SETSEL, change.start, change.end);
        SendMessageW(edit, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(change.replacement.c_str()));
        SendMessageW(edit, EM_SCROLLCARET, 0, 0);
        set(w, report, L"Updated " + kind + L" " + std::to_wstring(id) + L" in the draft. Check the links or save to disk.");
        redraw();
    }
    void check(bool save) {
        auto data = bytes();
        fs::path destination;
        if (save) {
            auto target = browse(w, L"Save mission bindings", bindings_filter, path, true);
            if (!target) return;
            destination = *target;
            if (_wcsicmp(destination.extension().c_str(), L".sybind")) {
                note(w, L"Choose a file name ending in .sybind.");
                return;
            }
        }
        std::string error;
        std::wstring warnings;
        if (!check_bindings(destination, program, project, data, error, &warnings)) {
            set(w, report, wide(error));
            if (error.starts_with("Binding line ")) {
                int row{};
                if (std::from_chars(error.data() + 13, error.data() + error.size(), row).ec == std::errc{} && row > 0) {
                    auto edit = GetDlgItem(w, source);
                    int start = int(SendMessageW(edit, EM_LINEINDEX, row - 1, 0));
                    if (start >= 0) {
                        auto len = SendMessageW(edit, EM_LINELENGTH, start, 0);
                        SetFocus(edit);
                        SendMessageW(edit, EM_SETSEL, start, start + len);
                        SendMessageW(edit, EM_SCROLLCARET, 0, 0);
                    }
                }
            }
            return;
        }
        if (!warnings.empty()) {
            auto message = save ? L"Draft saved. Review these bindings before testing.\r\n\r\n" + warnings
                                : L"The syntax is valid. Review these bindings before testing.\r\n\r\n" + warnings;
            set(w, report, warnings);
            note(w, message);
        } else if (!save) {
            set(w, report, L"Valid bindings for this map and rule program. Save and link to use them in the mission.");
        }
        if (!save) return;
        path = destination;
        EndDialog(w, IDOK);
    }
    void command(int id, int code) {
        if (code == CBN_SELCHANGE && (id == region || id == actor)) {
            if (id == actor) {
                const auto selected = chosen(actor);
                for (const auto& unit : project.placements) {
                    if (unit.id != selected) continue;
                    set(w, x, std::to_wstring(unit.cell.x));
                    set(w, y, std::to_wstring(unit.cell.y));
                    break;
                }
            }
            redraw();
            return;
        }
        if (code == EN_CHANGE && (id == x || id == y || id == source)) {
            if (id == source) cached_region.reset();
            if (id == source && GetDlgItem(w, report)) set(w, report, L"Source changed. Check to verify the current links.");
            redraw();
            return;
        }
        if (code != BN_CLICKED) return;
        switch (id) {
        case add_feed: link(L"feed", chosen(signal), chosen(mask)); break;
        case add_entity: link(L"entity", chosen(entity), chosen(actor)); break;
        case add_unit: link(L"unit", chosen(actor), chosen(player)); break;
        case add_owner: link(L"owner", chosen(region), chosen(actor)); break;
        case add_cell: {
            auto c = coords();
            if (!project.contains(c)) {
                note(w, L"Click a cell in the map or use X from 0 to " + std::to_wstring(project.width - 1) +
                     L" and Y from 0 to " + std::to_wstring(project.height - 1) + L".");
                return;
            }
            link(L"cell", chosen(region), unsigned(c.x), unsigned(c.y));
            break;
        }
        case map: case detail: pick_cell(id); break;
        case IDOK: case validate: check(false); break;
        case write_file: check(true); break;
        case undo: SendDlgItemMessageW(w, source, EM_UNDO, 0, 0); break;
        case IDCANCEL:
            if (bytes() == original || MessageBoxW(w, L"Discard changes to these bindings?", L"Mission bindings",
                    MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) EndDialog(w, IDCANCEL);
            break;
        }
    }
};

// Both views must include the last cell and ignore clicks in the margin.
static_assert([] {
    using Form = BindingForm;
    for (const Cell size : {Cell{1, max_map_size}, Cell{max_map_size, 1},
                            Cell{160, 96}, Cell{max_map_size, max_map_size}}) {
        const Cell corner{size.x - 1, size.y - 1};
        for (const bool zoom : {false, true}) {
            const int width = zoom ? Form::detail_width : Form::overview_size;
            const int height = zoom ? Form::detail_height : Form::overview_size;
            const auto grid = Form::Grid::fit(size.x, size.y, width, height, zoom, corner);
            const auto r = grid.rect(corner);
            if (r.right > width || r.bottom > height || grid.left < 0 || grid.top < 0 ||
                grid.at({r.right - 1, r.bottom - 1}) != corner ||
                grid.at({r.right, r.bottom - 1}) != Cell{-1, -1}) return false;
        }
    }
    return true;
}());

INT_PTR CALLBACK bindings_proc(HWND w, UINT message, WPARAM wp, LPARAM lp) {
    auto* form = reinterpret_cast<BindingForm*>(GetWindowLongPtrW(w, DWLP_USER));
    try {
        if (message == WM_INITDIALOG) {
            SetWindowLongPtrW(w, DWLP_USER, lp);
            form = reinterpret_cast<BindingForm*>(lp);
            form->w = w;
            form->setup();
            return TRUE;
        }
        if (!form) return FALSE;
        if (message == WM_DRAWITEM && (wp == BindingForm::map || wp == BindingForm::detail)) {
            form->draw(*reinterpret_cast<DRAWITEMSTRUCT*>(lp)); return TRUE;
        }
        if (message == WM_COMMAND) { form->command(LOWORD(wp), HIWORD(wp)); return TRUE; }
        if (message == WM_CLOSE) { form->command(IDCANCEL, BN_CLICKED); return TRUE; }
    } catch (const std::exception& ex) {
        note(w, wide(ex.what()));
        if (message == WM_INITDIALOG) EndDialog(w, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}

struct Editor {
    Campaign& accepted;
    fs::path& accepted_file;
    const fs::path& project;
    CampaignExport exporter;
    CampaignPlaytest playtest;
    Campaign draft;
    fs::path file;
    HWND w{};
    int row{-1};
    bool binding{}, dirty{}, committed{};

    bool selected() const { return row >= 0 && row < int(draft.missions.size()); }
    fs::path base() const {
        std::error_code ec;
        if (file.empty()) return fs::current_path(ec);
        return fs::absolute(file, ec).parent_path();
    }
    fs::path initial() const { return file.empty() ? project : file; }
    void enable(int id, bool yes) { EnableWindow(GetDlgItem(w, id), yes); }
    int choice(int id) const { return int(SendDlgItemMessageW(w, id, CB_GETCURSEL, 0, 0)); }
    void update_title() {
        auto title = std::wstring(L"Campaign designer    /    ") +
                     (file.empty() ? L"New campaign" : file.wstring()) + (dirty ? L"  *" : L"");
        SetWindowTextW(w, title.c_str());
    }
    void changed() {
        if (!dirty) { dirty = true; update_title(); }
    }
    void feedback(const std::wstring& message) { set(w, status, message); }
    bool reject(const std::wstring& message, int field_id = 0) {
        feedback(message);
        note(w, message);
        if (field_id) SetFocus(GetDlgItem(w, field_id));
        return false;
    }
    void route_box(int id, const std::string& target) {
        int index = 0;
        SendDlgItemMessageW(w, id, CB_RESETCONTENT, 0, 0);
        if (id != entry) SendDlgItemMessageW(w, id, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"End campaign"));
        for (std::size_t i = 0; i < draft.missions.size(); ++i) {
            const auto& m = draft.missions[i];
            auto text = display(m);
            if (id != entry && int(i) == row) text = L"Retry   ·   " + wide(m.id);
            if (m.id == target) index = int(i) + (id == entry ? 0 : 1);
            SendDlgItemMessageW(w, id, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
        }
        SendDlgItemMessageW(w, id, CB_SETCURSEL, index, 0);
    }
    void bind(std::wstring message = {}) {
        binding = true;
        update_title();
        set(w, campaign_title, wide(draft.title));
        set(w, campaign_id, wide(draft.id));
        set(w, menu_file, draft.menu.wstring());
        route_box(entry, draft.entry);
        SendDlgItemMessageW(w, mission_list, LB_RESETCONTENT, 0, 0);
        for (const auto& m : draft.missions) {
            auto item = (draft.entry == m.id ? L"*   " : L"    ") + display(m);
            SendDlgItemMessageW(w, mission_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.c_str()));
        }
        SendDlgItemMessageW(w, mission_list, LB_SETCURSEL, row, 0);
        SendDlgItemMessageW(w, plugin_list, LB_RESETCONTENT, 0, 0);
        for (const auto& p : draft.plugins)
            SendDlgItemMessageW(w, plugin_list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(p.c_str()));
        if (!draft.plugins.empty()) SendDlgItemMessageW(w, plugin_list, LB_SETCURSEL, 0, 0);
        enable(remove_plugin, !draft.plugins.empty());
        enable(add_plugin, draft.plugins.size() < 16);
        bool capacity = draft.missions.size() < 64;
        enable(add_current, !project.empty() && capacity);
        enable(import_map, capacity);
        enable(move_up, selected() && row > 0);
        enable(move_down, selected() && row + 1 < int(draft.missions.size()));
        enable(duplicate, selected() && capacity);
        enable(remove_mission, selected());
        enable(play_all, playtest && !draft.missions.empty());
        enable(play_selected, playtest && selected());
        enable(publish, exporter && !draft.missions.empty());
        enable(entry, !draft.missions.empty());
        for (int id = mission_id; id <= preview; ++id) enable(id, selected());
        const CampaignMission empty{};
        const auto& current = selected() ? draft.missions[row] : empty;
        set(w, mission_id, wide(current.id));
        set(w, mission_title, wide(current.title));
        set(w, briefing, lines(current.briefing));
        set(w, project_file, current.project.wstring());
        set(w, rule_file, current.rules.wstring());
        set(w, binding_file, current.bindings.wstring());
        set(w, player_id, std::to_wstring(current.winning_player));
        route_box(win_route, current.on_win);
        route_box(loss_route, current.on_loss);
        if (!message.empty()) message += L"\r\n";
        feedback(message + route_summary(draft));
        binding = false;
    }
    void setup() {
        binding = true;
        size_dialog(w, 1008, 630);
        button(w, make_new, L"New", 14, 12, 61);
        button(w, open_source, L"Open...", 81, 12, 70);
        button(w, save_source, L"Save", 157, 12, 66);
        button(w, save_as, L"Save as...", 229, 12, 89);
        button(w, verify, L"Check files", 336, 12, 103);
        button(w, play_all, L"Start campaign", 451, 12, 125);
        button(w, play_selected, L"Test mission", 582, 12, 115);
        button(w, publish, L"Export game...", 703, 12, 128);
        button(w, IDCANCEL, L"Close", 899, 12, 95);
        label(w, L"Campaign title", 14, 58, 92);
        field(w, campaign_title, 111, 53, 270, 128);
        label(w, L"Campaign ID", 394, 58, 81);
        field(w, campaign_id, 483, 53, 172, 64);
        label(w, L"Start mission", 669, 58, 85);
        combo(w, entry, 757, 53, 237);
        label(w, L"Shared menu", 14, 93, 90);
        field(w, menu_file, 111, 88, 706, 2048);
        button(w, browse_menu, L"Choose...", 826, 86, 92);
        button(w, clear_menu, L"Clear", 924, 86, 70);
        label(w, L"MISSIONS    /    * marks the start", 14, 131, 288);
        list(w, mission_list, 14, 153, 290, 174);
        button(w, add_current, L"Add current map", 14, 334, 142);
        button(w, import_map, L"Import .syd...", 162, 334, 142);
        button(w, move_up, L"Up", 14, 367, 48);
        button(w, move_down, L"Down", 67, 367, 58);
        button(w, duplicate, L"Duplicate", 130, 367, 83);
        button(w, remove_mission, L"Remove", 218, 367, 86);
        control(w, auto_link, L"BUTTON", L"Link new mission to selected victory", 16, 398, 288, 22,
                WS_TABSTOP | BS_AUTOCHECKBOX);
        CheckDlgButton(w, auto_link, BST_CHECKED);
        label(w, L"TRUSTED RULE PLUGINS    /    Native DLLs", 14, 435, 294);
        list(w, plugin_list, 14, 456, 290, 81);
        button(w, add_plugin, L"Add trusted DLL...", 14, 545, 152);
        button(w, remove_plugin, L"Remove DLL", 172, 545, 132);
        label(w, L"Only list DLLs you trust. They run native code in the game. Opening this editor does not run them.",
              14, 581, 297, 46);
        label(w, L"Mission ID", 328, 131, 143);
        label(w, L"Mission title", 525, 131, 292);
        label(w, L"Winning player ID", 872, 131, 128);
        field(w, mission_id, 328, 153, 185, 64);
        field(w, mission_title, 525, 153, 335, 128);
        field(w, player_id, 872, 153, 122, 10);
        label(w, L"Briefing shown to the player", 328, 187, 530);
        field(w, briefing, 328, 208, 666, 8192, 86);
        label(w, L"Map    .syd", 328, 313, 95);
        field(w, project_file, 425, 307, 492, 2048);
        button(w, browse_project, L"Map...", 924, 305, 70);
        label(w, L"Rules", 328, 346, 90);
        field(w, rule_file, 425, 341, 278, 2048);
        button(w, edit_rules, L"Edit rules...", 711, 339, 106);
        button(w, browse_rules, L".syrules...", 826, 339, 92);
        button(w, clear_rules, L"Clear", 924, 339, 70);
        label(w, L"Bindings", 328, 380, 92);
        field(w, binding_file, 425, 375, 278, 2048);
        button(w, edit_bindings, L"Edit bindings...", 711, 373, 106);
        button(w, browse_bindings, L".sybind...", 826, 373, 92);
        button(w, clear_bindings, L"Clear", 924, 373, 70);
        label(w, L"After victory", 328, 416, 300);
        label(w, L"After defeat", 669, 416, 300);
        combo(w, win_route, 328, 435, 325);
        combo(w, loss_route, 669, 435, 325);
        button(w, apply_edit, L"Apply changes", 328, 475, 143);
        button(w, preview, L"Preview briefing", 478, 475, 153);
        label(w, L"Rules and bindings are optional. A mission can branch, retry or end the campaign.", 645, 473, 349, 41);
        field(w, status, 328, 518, 666, 16384, 98, true);
        row = draft.missions.empty() ? -1 : 0;
        if (draft.id.empty() && draft.title.empty()) { draft.id = "campaign_1"; draft.title = "New campaign"; }
        bind(project.empty() ? L"Save a map in Studio to enable Add current map. Import .syd works independently."
                             : L"Add current map reads the saved version on disk. Save edits in Studio first.");
    }
    bool apply() {
        auto next = draft;
        next.title = utf8(value(w, campaign_title));
        next.id = utf8(value(w, campaign_id));
        next.menu = value(w, menu_file);
        if (!valid_id(next.id)) return reject(L"Use a campaign ID with 1 to 64 letters A-Z, digits, dots, _ or -.", campaign_id);
        if (next.title.find_first_not_of(' ') == std::string::npos || next.title.size() > 128)
            return reject(L"Give the campaign a title of 1 to 128 UTF-8 bytes.", campaign_title);
        auto route = [&](int i) {
            return i < 0 || i >= int(draft.missions.size()) ? std::string{} : draft.missions[i].id;
        };
        next.entry = route(choice(entry));
        if (selected()) {
            auto& m = next.missions[row];
            m.id = utf8(value(w, mission_id));
            m.title = utf8(value(w, mission_title));
            m.briefing = utf8(value(w, briefing));
            std::erase(m.briefing, '\r');
            m.project = value(w, project_file);
            m.rules = value(w, rule_file);
            m.bindings = value(w, binding_file);
            m.on_win = route(choice(win_route) - 1);
            m.on_loss = route(choice(loss_route) - 1);
            if (!valid_id(m.id)) return reject(L"Use a mission ID with 1 to 64 letters A-Z, digits, dots, _ or -.", mission_id);
            for (auto& other : next.missions) if (&other != &m && other.id == m.id)
                return reject(L"Choose a different mission ID. This one already belongs to " + wide(other.title) + L".", mission_id);
            if (m.title.find_first_not_of(' ') == std::string::npos || m.title.size() > 128)
                return reject(L"Enter a mission title of 1 to 128 UTF-8 bytes.", mission_title);
            if (m.briefing.size() > 4096)
                return reject(L"The briefing is longer than 4096 UTF-8 bytes. Shorten it before changing missions.", briefing);
            auto number = utf8(value(w, player_id));
            auto end = number.data() + number.size();
            auto parsed = std::from_chars(number.data(), end, m.winning_player);
            if (parsed.ec != std::errc{} || parsed.ptr != end || !m.winning_player || m.winning_player > 2'000'000'000)
                return reject(L"Enter a positive winning player ID up to 2,000,000,000.", player_id);
            if (m.project.empty()) return reject(L"Choose a saved .syd map for this mission.", project_file);
            if (!m.bindings.empty() && m.rules.empty()) return reject(L"Choose the matching .syrules program or clear the bindings.", rule_file);
            replace_links(next, draft.missions[row].id, m.id);
        }
        if (draft != next) {
            draft = std::move(next);
            changed();
        }
        return true;
    }
    bool verify_files() {
        if (!apply()) return false;
        std::string error;
        if (!validate_campaign_files(draft, base(), error)) return reject(wide(error));
        bind(L"All referenced files passed validation. No native plugins were loaded.");
        return true;
    }
    void keep() {
        accepted = draft;
        accepted_file = file;
        committed = true;
        dirty = false;
    }
    bool save(bool another) {
        if (!apply()) return false;
        std::string error;
        if (!validate_campaign(draft, error)) return reject(wide(error));
        auto destination = file;
        if (another || destination.empty()) {
            auto chosen = browse(w, L"Save campaign manifest", campaign_filter,
                                 file.empty() ? project.parent_path() / "campaign.sycampaign" : file, true);
            if (!chosen) return false;
            destination = *chosen;
            if (_wcsicmp(destination.extension().c_str(), L".sycampaign"))
                return reject(L"Use the .sycampaign extension so the campaign can be opened later.");
        }
        auto next = draft;
        if (destination != file) rebase(next, base(), destination.parent_path());
        if (!save_campaign(next, destination, error)) return reject(wide(error));
        draft = std::move(next);
        file = std::move(destination);
        keep();
        bind(L"Saved " + file.wstring() + L". Check files before publishing.");
        return true;
    }
    bool may_replace() {
        if (!dirty) return true;
        auto result = MessageBoxW(w, L"Save changes to this campaign before leaving it?", L"Campaign designer",
                                  MB_YESNOCANCEL | MB_ICONQUESTION);
        return result == IDNO || (result == IDYES && save(false));
    }
    void open() {
        auto path = browse(w, L"Open a campaign manifest", campaign_filter, initial());
        if (!path || !may_replace()) return;
        Campaign next;
        std::string error;
        if (!load_campaign(*path, next, error)) { reject(wide(error)); return; }
        file = *path;
        draft = std::move(next);
        row = 0;
        keep();
        bind(L"Opened " + file.wstring() + L". Use Check files to find missing maps, rules or plugins.");
    }
    void add_map(const fs::path& path) {
        if (!apply() || draft.missions.size() >= 64) return;
        if (path.empty()) { reject(L"Save a .syd map in Studio first, or use Import .syd."); return; }
        Project loaded;
        std::string error;
        if (!load_project(path, loaded, error)) { reject(path.wstring() + L"\r\n" + wide(error)); return; }
        CampaignMission m;
        m.id = generated_id(draft);
        m.title = loaded.title;
        m.project = relative_if_local(fs::absolute(path), base());
        if (draft.missions.empty()) draft.entry = m.id;
        std::wstring summary = L"Added map " + path.filename().wstring() + L".";
        if (selected() && IsDlgButtonChecked(w, auto_link) == BST_CHECKED) {
            auto& from = draft.missions[row];
            if (from.on_win.empty()) {
                from.on_win = m.id;
                summary += L" Victory in " + wide(from.id) + L" now leads to " + wide(m.id) + L".";
            } else summary += L" Existing victory link kept. Choose a route manually.";
        }
        draft.missions.push_back(std::move(m));
        row = int(draft.missions.size()) - 1;
        changed();
        bind(summary);
    }
    void clone() {
        if (!selected() || !apply() || draft.missions.size() >= 64) return;
        auto copy = draft.missions[row];
        auto id = generated_id(draft);
        if (copy.on_win == copy.id) copy.on_win = id;
        if (copy.on_loss == copy.id) copy.on_loss = id;
        copy.id = id;
        if (copy.title.size() <= 121) copy.title += " (copy)";
        draft.missions.insert(draft.missions.begin() + row + 1, std::move(copy));
        ++row;
        changed();
        bind(L"Copied the mission. Both missions reference the same saved map until you change its path.");
    }
    void erase() {
        if (!selected() || !apply()) return;
        auto id = draft.missions[row].id;
        int links = 0;
        for (const auto& m : draft.missions) if (m.id != id) links += int(m.on_win == id) + int(m.on_loss == id);
        auto text = L"Remove " + wide(id) + L" from the campaign? The source map will stay on disk.";
        if (links) text += L"\r\n" + std::to_wstring(links) + L" incoming routes will now end the campaign.";
        if (MessageBoxW(w, text.c_str(), L"Remove mission", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
        draft.missions.erase(draft.missions.begin() + row);
        replace_links(draft, id, {});
        row = std::min(row, int(draft.missions.size()) - 1);
        if (draft.entry.empty() && !draft.missions.empty()) draft.entry = draft.missions.front().id;
        changed();
        bind();
    }
    void pick_asset(int id, const wchar_t* filter, const wchar_t* title) {
        auto path = browse(w, title, filter, initial());
        if (!path) return;
        set(w, id, relative_if_local(*path, base()).wstring());
        changed();
    }
    void edit_program() {
        if (!selected()) return;
        fs::path source = value(w, rule_file);
        if (!source.empty()) source = (base() / source).lexically_normal();
        if (!edit_rule_program(w, source) || source.empty()) return;
        set(w, rule_file, relative_if_local(source, base()).wstring());
        changed();
        feedback(L"Rules saved. Check existing bindings against the updated rule IDs, then save the campaign.");
    }
    void edit_links() {
        if (!selected() || !apply()) return;
        auto& mission = draft.missions[row];
        if (mission.rules.empty()) {
            reject(L"Use Edit rules to create a program, or choose a saved .syrules file first.", rule_file);
            return;
        }
        auto map_path = (base() / mission.project).lexically_normal();
        auto program_path = (base() / mission.rules).lexically_normal();
        Project world;
        rules::Program program;
        std::string error;
        if (!load_project(map_path, world, error)) {
            reject(map_path.wstring() + L"\r\n" + wide(error), project_file);
            return;
        }
        if (!rules::load_program_file(program_path, program, error)) {
            reject(program_path.wstring() + L"\r\n" + wide(error), rule_file);
            return;
        }
        auto path = mission.bindings.empty() ? fs::path{} : (base() / mission.bindings).lexically_normal();
        auto text = binding_text(path);
        std::erase(text, '\r');
        if (path.empty()) { path = program_path; path.replace_extension(L".sybind"); }
        BindingForm form{world, program, path, std::move(text)};
        if (modal(w, bindings_proc, &form) != IDOK) return;
        auto linked = relative_if_local(form.path, base());
        if (linked != mission.bindings) changed();
        mission.bindings = std::move(linked);
        bind(L"Saved " + form.path.filename().wstring() + L". Save the campaign to keep the mission link.");
    }
    void plugin(bool adding) {
        if (!apply()) return;
        if (adding) {
            if (draft.plugins.size() >= 16) { reject(L"A campaign can list up to 16 native plugins."); return; }
            auto path = browse(w, L"Select a trusted native rule provider", plugin_filter, initial());
            if (!path) return;
            auto saved = relative_if_local(*path, base());
            for (const auto& p : draft.plugins) {
                if (!_wcsicmp((base() / p).lexically_normal().c_str(), path->lexically_normal().c_str())) {
                    reject(L"This DLL is already listed."); return;
                }
            }
            draft.plugins.push_back(std::move(saved));
        } else {
            auto i = int(SendDlgItemMessageW(w, plugin_list, LB_GETCURSEL, 0, 0));
            if (i < 0 || i >= int(draft.plugins.size())) return;
            draft.plugins.erase(draft.plugins.begin() + i);
        }
        changed();
        bind(adding ? L"Added a DLL reference. Only the game or playtest may execute it."
                    : L"Removed the reference. The DLL remains on disk.");
    }
    void launch(int id) {
        if (!verify_files()) return;
        std::string error;
        if (id == publish) {
            if (!exporter) return;
            if (exporter(w, draft, file, error)) feedback(L"Export completed.");
            else if (!error.empty()) reject(wide(error));
            return;
        }
        if (!playtest || !selected()) return;
        const auto start = id == play_all ? draft.entry : draft.missions[row].id;
        if (playtest(w, draft, file, start, error)) feedback(L"Returned from playtest at " + wide(start) + L".");
        else if (!error.empty()) reject(wide(error));
    }
    void command(int id, int code) {
        if (binding) return;
        if (code == EN_CHANGE && id != status) { changed(); return; }
        if (id == mission_list) {
            if (code == LBN_SELCHANGE) {
                int target = int(SendDlgItemMessageW(w, mission_list, LB_GETCURSEL, 0, 0));
                if (target >= 0 && target < int(draft.missions.size()) && apply()) { row = target; bind(); }
                else SendDlgItemMessageW(w, mission_list, LB_SETCURSEL, row, 0);
            } else if (code == LBN_DBLCLK) launch(play_selected);
            return;
        }
        if (code == CBN_SELCHANGE && (id == win_route || id == loss_route || id == entry)) {
            changed();
            return;
        }
        if (code != BN_CLICKED) return;
        switch (id) {
        case IDCANCEL: if (may_replace()) EndDialog(w, committed ? IDOK : IDCANCEL); break;
        case make_new:
            if (!may_replace()) return;
            draft = {};
            draft.id = "campaign_1";
            draft.title = "New campaign";
            row = -1;
            file.clear();
            dirty = false;
            bind();
            break;
        case open_source: open(); break;
        case save_source: save(false); break;
        case save_as: save(true); break;
        case verify: verify_files(); break;
        case publish: case play_all: case play_selected: launch(id); break;
        case browse_menu: pick_asset(menu_file, menu_filter, L"Choose a campaign-wide menu"); break;
        case clear_menu: set(w, menu_file, {}); break;
        case add_current: add_map(project); break;
        case import_map:
            if (auto path = browse(w, L"Add a saved map as a mission", project_filter, initial())) add_map(*path);
            break;
        case move_up: case move_down: {
            int to = row + (id == move_up ? -1 : 1);
            if (selected() && to >= 0 && to < int(draft.missions.size()) && apply()) {
                std::swap(draft.missions[row], draft.missions[to]);
                row = to;
                changed();
                bind(L"Changed display order. The entry and all outcome links are preserved.");
            }
            break;
        }
        case duplicate: clone(); break;
        case remove_mission: erase(); break;
        case add_plugin: case remove_plugin: plugin(id == add_plugin); break;
        case browse_project: pick_asset(project_file, project_filter, L"Replace the selected mission map"); break;
        case browse_rules: pick_asset(rule_file, rules_filter, L"Choose a rules program for this mission"); break;
        case edit_rules: edit_program(); break;
        case clear_rules: set(w, rule_file, {}); set(w, binding_file, {}); break;
        case browse_bindings: pick_asset(binding_file, bindings_filter, L"Choose mission world bindings"); break;
        case edit_bindings: edit_links(); break;
        case clear_bindings: set(w, binding_file, {}); break;
        case IDOK: case apply_edit: if (apply()) bind(L"Applied to the draft. Save to write the manifest."); break;
        case preview:
            if (selected() && apply()) {
                bind();
                Brief b{draft, draft.missions[row], "Briefing preview", true};
                modal(w, brief_proc, &b);
            }
            break;
        }
    }
};

INT_PTR CALLBACK editor_proc(HWND w, UINT message, WPARAM wp, LPARAM lp) {
    auto* editor = reinterpret_cast<Editor*>(GetWindowLongPtrW(w, DWLP_USER));
    try {
        if (message == WM_INITDIALOG) {
            SetWindowLongPtrW(w, DWLP_USER, lp);
            editor = reinterpret_cast<Editor*>(lp);
            editor->w = w;
            editor->setup();
            return TRUE;
        }
        if (!editor) return FALSE;
        if (message == WM_COMMAND) { editor->command(LOWORD(wp), HIWORD(wp)); return TRUE; }
        if (message == WM_CLOSE) { editor->command(IDCANCEL, BN_CLICKED); return TRUE; }
    } catch (const std::exception& ex) {
        note(w, wide(ex.what()));
        if (message == WM_INITDIALOG) EndDialog(w, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}
} // namespace

bool edit_campaign(HWND owner, Campaign& c, fs::path& file, const fs::path& project,
                   CampaignExport exporter, CampaignPlaytest playtest) {
    Editor editor{c, file, project, exporter, playtest, c, file};
    return modal(owner, editor_proc, &editor) == IDOK;
}
bool show_campaign_briefing(HWND owner, const Campaign& campaign, const CampaignMission& mission,
                            std::string_view heading) {
    Brief context{campaign, mission, heading};
    return modal(owner, brief_proc, &context) == IDOK;
}
} // namespace sy
