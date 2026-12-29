#include "app_win.hpp"

#include "audio_win.hpp"
#include "studio_win.hpp"
#include "landscape.hpp"
#include "catalog_win.hpp"
#include "rts_behaviors.hpp"
#include "campaign_player.hpp"
#include "campaign_win.hpp"
#include "content.hpp"
#include "look_win.hpp"
#include "menu_win.hpp"
#include "mission_win.hpp"
#include "mission_editor_win.hpp"
#include "mission_playtest.hpp"
#include "group_orders.hpp"
#include "mp_session.hpp"
#include "pack_playtest.hpp"
#include "plugin_host.hpp"
#include "rules_win.hpp"
#include "rts_editor_win.hpp"
#include "rts_player_win.hpp"
#include "rts_playtest.hpp"
#include "sample.hpp"
#include "sim.hpp"
#include "sprite_win.hpp"
#include "starter.hpp"
#include "map_edit.hpp"
#include "strategy_win.hpp"
#include "variant.hpp"
#include "view_win.hpp"

#include <commdlg.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace sy {
namespace {
using Clock = std::chrono::steady_clock;
namespace fs = std::filesystem;

enum Control {
    open_file = 100, save_file, undo, redo, play, pause, step, restart, export_build,
    tool, delay, apply_delay, pair_gp, pair_gs, pair_ps, rain_toggle, speed_toggle,
    project_menu, session_menu, new_brinehook, new_signal_hill, mission_settings, export_archive,
    save_session, load_session, write_replay, inspect_replay, unit_workshop, toggle_sound,
    menu_workshop, load_plugin, unload_plugins, main_menu, network_host, network_join,
    lobby_action, network_leave, rule_workshop, new_blank, sprite_workshop, export_coop_kit, session_diagnostics,
    strategy_lab, look_workshop, campaign_workshop, new_mesa, new_pass, resize_world, fit_world,
    stroke_mode, stamp_size, new_valley, copy_region, paste_region, rotate_region, mirror_region,
    mission_designer, mission_briefing, new_relay, new_escort,
    skirmish_designer, new_frontier, game_workspace, surface_browser,
    first_extension = 5000
};
enum Brush {
    select_actor, move_actor, select_terrain, stamp_terrain, dirt, road, rail, concrete, grass, water, flood, drain_region,
    raise, lower, place_first
};
enum class StrokeMode { freehand, line, rectangle, fill };
constexpr Brush base_brushes[] = {select_actor, select_terrain, stamp_terrain, dirt, road, rail, concrete,
                                  grass, water, raise, lower};
enum class ExportKind { folder, archive, coop };

struct Timing {
    std::array<double, 256> milliseconds{};
    std::size_t count{}, next{};

    void sample(Clock::duration duration) {
        milliseconds[next] = std::chrono::duration<double, std::milli>(duration).count();
        next = (next + 1) % milliseconds.size();
        count = std::min(count + 1, milliseconds.size());
    }

    std::wstring summary() const {
        if (!count) return L"No samples yet";
        auto sorted = milliseconds;
        std::sort(sorted.begin(), sorted.begin() + static_cast<std::ptrdiff_t>(count));
        const auto p95 = (95 * count + 99) / 100 - 1;
        std::wostringstream out;
        out << std::fixed << std::setprecision(2) << L"median " << sorted[count / 2]
            << L" ms, p95 " << sorted[p95] << L" ms (" << count << L" samples)";
        return out.str();
    }
};

constexpr COLORREF panel_color = RGB(24, 33, 40);
constexpr COLORREF edge_color = RGB(53, 68, 78);
constexpr COLORREF text_color = RGB(225, 232, 224);
constexpr COLORREF quiet_color = RGB(155, 169, 174);
constexpr COLORREF amber = RGB(239, 190, 105);
constexpr COLORREF green = RGB(138, 206, 157);
constexpr COLORREF danger = RGB(252, 150, 118);

std::wstring widen(const std::string& utf8) {
    if (utf8.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring result(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), result.data(), size);
    return result;
}

fs::path binary_directory() {
    std::wstring path(32768, L'\0');
    const DWORD used = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    path.resize(used < path.size() ? used : 0);
    return fs::path(path).parent_path();
}

std::wstring clock_text(int ticks) {
    const int seconds = std::max(0, ticks) / ticks_per_second;
    wchar_t time[24]{};
    swprintf_s(time, L"%02d:%02d", seconds / 60, seconds % 60);
    return time;
}

void fill(HDC dc, RECT rect, COLORREF color) {
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

void label(HDC dc, int x, int y, const std::wstring& value, COLORREF color) {
    SetTextColor(dc, color);
    TextOutW(dc, x, y, value.c_str(), static_cast<int>(value.size()));
}

bool hostile(Actor kind) {
    return kind == Actor::raider || kind == Actor::enemy_walker;
}

bool friendly_mobile(Actor kind) {
    return kind == Actor::walker || kind == Actor::crawler || kind == Actor::scout;
}

const wchar_t* objective_name(ObjectiveMode mode) {
    switch (mode) {
    case ObjectiveMode::evacuation: return L"Evacuation";
    case ObjectiveMode::elimination: return L"Elimination";
    case ObjectiveMode::survival: return L"Survival";
    }
    return L"Mission";
}

const wchar_t* mission_status_label(MissionObjectiveStatus status) {
    switch (status) {
    case MissionObjectiveStatus::hidden: return L"Hidden";
    case MissionObjectiveStatus::active: return L"Active";
    case MissionObjectiveStatus::complete: return L"Complete";
    case MissionObjectiveStatus::failed: return L"Failed";
    }
    return L"Unknown";
}

RECT selection_rect(POINT a, POINT b) {
    return {std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x) + 1, std::max(a.y, b.y) + 1};
}

bool dragged(POINT a, POINT b) {
    return std::abs(a.x - b.x) >= std::max(4, GetSystemMetrics(SM_CXDRAG)) ||
           std::abs(a.y - b.y) >= std::max(4, GetSystemMetrics(SM_CYDRAG));
}

fs::path menu_sidecar(const fs::path& project) {
    auto result = project;
    result.replace_extension(L".symenu");
    return result;
}

fs::path sprite_sidecar(const fs::path& project) {
    auto result = project;
    result.replace_extension(L".sysprites");
    return result;
}

fs::path look_sidecar(const fs::path& project) {
    auto result = project;
    result.replace_extension(L".sylook");
    return result;
}

fs::path checkpoint_file(const Campaign& campaign) {
    wchar_t path[32768]{};
    const auto size = GetEnvironmentVariableW(L"LOCALAPPDATA", path, static_cast<DWORD>(std::size(path)));
    if (!size || size >= std::size(path)) return {};
    return fs::path(path) / L"Switchyard" / L"Campaigns" / (widen(campaign.id) + L".syprogress");
}

class Desktop {
public:
    Desktop(Project project, bool player, fs::path file, MenuDocument menu, SpriteBank sprites, SceneLook look, int startup,
            std::optional<Campaign> campaign = {}, fs::path root = {}, bool persist = true, std::string preview_entry = {})
        : project_(std::move(project)), saved_project_(project_), authored_menu_(std::move(menu)), saved_menu_(authored_menu_),
          sprites_(std::move(sprites)), look_(look), saved_look_(look), player_(player), startup_(startup),
          project_path_(std::move(file)), campaign_(std::move(campaign)), campaign_root_(std::move(root)),
          persist_campaign_(persist), preview_entry_(std::move(preview_entry)) {
        view_.set_sprites(&sprites_);
        view_.set_look(&look_);
        if (player_ && !campaign_ && !project_.skirmish && !project_.scene) start(true);
    }
    ~Desktop() {
        if (font_) DeleteObject(font_);
        if (title_font_) DeleteObject(title_font_);
    }

    int show(HINSTANCE instance, int mode);
    int prove_mission(const fs::path& orders, const fs::path& report);

private:
    static LRESULT CALLBACK dispatch(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT handle(UINT msg, WPARAM wparam, LPARAM lparam);
    HWND control(int id) const { return GetDlgItem(hwnd_, id); }
    bool playing() const { return session_ || multiplayer_; }
    const Project& world() const { return multiplayer_ ? multiplayer_->game().project() : session_ ? session_->project() : project_; }
    const Snapshot* snapshot() const {
        return multiplayer_ ? &multiplayer_->game().snapshot() : session_ ? &session_->snapshot() : nullptr;
    }
    void make_controls();
    void layout();
    void update_controls();
    void paint(HDC dc);
    void panel(HDC dc);
    void tactical_panel(HDC dc, int left, const Snapshot* state);
    void mission_panel(HDC, int left, const Snapshot&);
    void show_mission_briefing();
    const MissionRouteOrder* selected_route() const;
    void draw_selected_route(HDC) const;
    bool apply_visual_mission(std::optional<MissionDocument>, std::string& error);
    void command(int id);
    void start(bool paused);
    void advance();
    void play_events();
    void start_network(bool host);
    void show_diagnostics();
    bool send_order(OrderType action, std::uint32_t actor, std::uint32_t target, Cell destination = {});
    void edit(POINT point);
    void paint_cell(Cell cell, int brush);
    void stamp(Cell center, int brush);
    void finish_stroke();
    void use_terrain_stamp(Cell origin);
    int active_brush() const;
    void update_brush_menu();
    void choose_brush(Brush brush);
    std::optional<bool> brush_menu_rts_;
    StrokeMode active_stroke() const;
    void reset_camera();
    void walk_order(POINT point);
    bool commandable(std::uint32_t id) const;
    void set_play_selection(std::span<const std::uint32_t> ids, bool add);
    void finish_selection(POINT);
    void stop_selection();
    void reset_selection();
    bool can_queue_group(std::size_t count);
    void remember();
    bool file_dialog(bool save, fs::path fixed = {});
    int surface_{};
    void games();
public:
    void set_book(Campaign game, fs::path file) { draft_campaign_=std::move(game);draft_campaign_path_=std::move(file); }
private:
    void publish(ExportKind kind = ExportKind::folder);
    void show_menu(int button);
    void session_file(int id);
    bool allow_project_replacement();
    void draw_button(const DRAWITEMSTRUCT& button);
    void select_plugin();
    void show_game_menu();
    void show_match_menu(MenuRole role);
    void begin_campaign(bool resume);
    void conclude_campaign_mission();
    void finish_branch(bool won);
    void run_skirmish();
    void run_scene();
    std::optional<std::pair<fs::path, fs::path>> skirmish_trial_;
    int trial_result_{9};
    bool enter_campaign_mission(const CampaignProgress&, std::string_view heading);
    void remember_checkpoint(const CampaignProgress&);
    void reset_session_ui(bool paused);
    static bool export_authored_campaign(HWND, const Campaign&, const fs::path&, std::string&);
    static bool preview_authored_campaign(HWND, const Campaign&, const fs::path&, const std::string&, std::string&);
    MenuDocument menu_for_session() const;
    void load_authored_menu();
    void load_authored_sprites();
    void load_authored_look();
    void refresh() { if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE); }

    HWND hwnd_{};
    HFONT font_{};
    HFONT title_font_{};
    RECT client_{}, viewport_{};
    Project project_;
    Project saved_project_;
    MenuDocument authored_menu_;
    MenuDocument saved_menu_;
    SpriteBank sprites_;
    SceneLook look_, saved_look_;
    WorldView view_;
    GameAudio sound_;
    PluginHost plugins_;
    Camera camera_;
    bool player_{};
    bool sprites_dirty_{};
    int startup_{};
    bool rain_{true};
    bool panning_{};
    bool painting_{};
    bool dirty_stroke_{};
    bool paused_{};
    int speed_{1};
    std::uint32_t selected_{};
    std::vector<std::uint32_t> selected_units_;
    std::array<std::vector<std::uint32_t>, 9> control_groups_;
    std::optional<POINT> selection_start_;
    POINT selection_end_{};
    bool additive_selection_{};
    std::optional<Cell> hover_;
    std::optional<Cell> last_cell_;
    std::optional<Cell> stroke_start_;
    std::optional<std::pair<Cell, Cell>> selected_region_;
    std::optional<TerrainStamp> terrain_clipboard_;
    std::vector<bool> painted_;
    std::vector<bool> water_exclusions_;
    POINT pan_start_{};
    std::unique_ptr<Session> session_;
    std::unique_ptr<MultiSession> multiplayer_;
    std::vector<Project> undo_, redo_;
    fs::path project_path_;
    std::optional<Campaign> campaign_;
    fs::path campaign_root_;
    bool persist_campaign_{};
    std::string preview_entry_;
    CampaignProgress campaign_progress_;
    std::string active_campaign_mission_;
    bool campaign_outcome_recorded_{};
    Campaign draft_campaign_;
    fs::path draft_campaign_path_;
    std::wstring status_;
    std::wstring activity_;
    Timing draw_timing_, tick_timing_, net_timing_;
    std::vector<Event> trace_;
    Clock::time_point previous_{Clock::now()};
    Clock::duration accumulated_{};
};

int Desktop::show(HINSTANCE instance, int mode) {
    WNDCLASSW window{};
    window.lpfnWndProc = dispatch;
    window.hInstance = instance;
    window.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    window.lpszClassName = L"SwitchyardDesktop";
    RegisterClassW(&window);
    const auto title = campaign_ ? widen(campaign_->title) : player_ ? widen(project_.title) : L"Switchyard Studio";
    hwnd_ = CreateWindowExW(0, window.lpszClassName, title.c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                            CW_USEDEFAULT, CW_USEDEFAULT, 1240, 805, nullptr, nullptr, instance, this);
    if (!hwnd_) return 1;
    ShowWindow(hwnd_, mode);
    reset_camera();
    UpdateWindow(hwnd_);
    if (player_ || startup_) PostMessageW(hwnd_, WM_APP + 1, static_cast<WPARAM>(startup_), 0);
    if (!player_ && !startup_ && (project_path_.empty() || !draft_campaign_path_.empty()))
        PostMessageW(hwnd_,WM_COMMAND,game_workspace,0);
    MSG message{};
    int next{};
    while ((next = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (!player_ && message.message==WM_KEYDOWN && !painting_ && !selection_start_ &&
            (message.hwnd==hwnd_ || IsChild(hwnd_, message.hwnd)) &&
            (message.wParam==VK_F2 || (message.wParam=='S' && GetKeyState(VK_CONTROL)<0))) {
            if (!(message.lParam & (1L<<30))) command(message.wParam==VK_F2?game_workspace:save_file);
            continue;
        }
        if (!player_ && message.message == WM_KEYDOWN && message.wParam == VK_F5 &&
            (message.hwnd == hwnd_ || IsChild(hwnd_, message.hwnd))) {
            if (!painting_ && !selection_start_ && !(message.lParam & (1L << 30))) command(play);
            continue;
        }
        const bool cancel_canvas_tool = message.hwnd == hwnd_ && message.message == WM_KEYDOWN &&
            message.wParam == VK_ESCAPE && (painting_ || selection_start_ || (!playing() &&
                (active_brush() == select_terrain || active_brush() == stamp_terrain)));
        if (cancel_canvas_tool || !IsDialogMessageW(hwnd_, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return next < 0 ? 1 : static_cast<int>(message.wParam);
}

LRESULT CALLBACK Desktop::dispatch(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<Desktop*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<Desktop*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    return self ? self->handle(msg, wparam, lparam) : DefWindowProcW(hwnd, msg, wparam, lparam);
}

void Desktop::make_controls() {
    font_ = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    title_font_ = CreateFontW(-21, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                              OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    const auto add = [&](int id, const wchar_t* type, const wchar_t* name, DWORD style) {
        HWND widget = CreateWindowExW(type[0] == L'E' ? WS_EX_CLIENTEDGE : 0, type, name,
           WS_CHILD | WS_VISIBLE | WS_TABSTOP | style, 0, 0, 100, 29, hwnd_,
           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
        SendMessageW(widget, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        return widget;
    };
    const auto button = [&](int id, const wchar_t* name) { add(id, L"BUTTON", name, BS_OWNERDRAW); };
    button(fit_world, L"Fit map");
    if (!player_) {
        button(project_menu, L"Project");
        button(game_workspace,L"Games   F2");
        button(surface_browser,L"Terrain library");
        button(open_file, L"Open");
        button(save_file, L"Save as");
        button(undo, L"Undo");
        button(redo, L"Redo");
        button(play, L"Playtest");
        button(skirmish_designer, L"Edit bases and units");
        button(step, L"Step");
        button(export_build, L"Export game");
        add(tool, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL);
        update_brush_menu();
        const auto modes = add(stroke_mode, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL);
        for (auto* name : {L"Freehand", L"Line", L"Rectangle", L"Fill region"})
            SendMessageW(modes, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
        SendMessageW(modes, CB_SETCURSEL, 0, 0);
        const auto sizes = add(stamp_size, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL);
        for (auto* name : {L"1 × 1", L"3 × 3", L"5 × 5", L"9 × 9"})
            SendMessageW(sizes, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
        SendMessageW(sizes, CB_SETCURSEL, 0, 0);
        button(copy_region, L"Copy region");
        button(rotate_region, L"Rotate 90°");
        button(mirror_region, L"Mirror");
        add(delay, L"EDIT", L"20", ES_NUMBER | ES_AUTOHSCROLL);
        SendMessageW(control(delay), EM_SETLIMITTEXT, 4, 0);
        button(apply_delay, L"Apply");
    }
    button(pause, L"Pause");
    button(restart, L"Restart");
    button(session_menu, L"Session");
    button(mission_briefing, L"Mission briefing");
    button(pair_gp, L"Gantry + Pumps");
    button(pair_gs, L"Gantry + Sentry");
    button(pair_ps, L"Pumps + Sentry");
    button(rain_toggle, L"Weather on");
    button(speed_toggle, L"Speed 1x");
    update_controls();
}

void Desktop::layout() {
    GetClientRect(hwnd_, &client_);
    viewport_ = {0, 88, client_.right - 238, client_.bottom - 29};
    int x = 15;
    if(!player_) MoveWindow(control(game_workspace),client_.right-125,8,108,30,TRUE);
    for (const auto [id, width] : std::initializer_list<std::pair<int, int>>{
             {project_menu, 73}, {open_file, 64}, {save_file, 77}, {undo, 59}, {redo, 59}, {play, 86},
             {pause, 76}, {step, 61}, {restart, 78}, {export_build, 112}, {rain_toggle, 80}, {speed_toggle, 86}}) {
        if (control(id)) {
            MoveWindow(control(id), x, 47, width, 30, TRUE);
            x += width + 6;
        }
    }
    const int left = viewport_.right + 15;
    MoveWindow(control(fit_world), viewport_.right - 93, viewport_.bottom - 36, 82, 25, TRUE);
    if (!player_) {
        MoveWindow(control(skirmish_designer), left, project_.skirmish||project_.scene ? 208 : 414, 208, 32, TRUE);
        MoveWindow(control(surface_browser),left,project_.skirmish||project_.scene?248:455,208,32,TRUE);
        MoveWindow(control(tool), left, 139, 208, 310, TRUE);
        MoveWindow(control(stroke_mode), left, 165, 136, 134, TRUE);
        MoveWindow(control(stamp_size), left + 142, 165, 66, 134, TRUE);
        MoveWindow(control(copy_region), left, 165, 208, 25, TRUE);
        MoveWindow(control(rotate_region), left, 165, 101, 25, TRUE);
        MoveWindow(control(mirror_region), left + 107, 165, 101, 25, TRUE);
        MoveWindow(control(delay), left, 215, 123, 28, TRUE);
        MoveWindow(control(apply_delay), left + 130, 215, 78, 28, TRUE);
    }
    MoveWindow(control(pair_gp), left, 368, 208, 32, TRUE);
    MoveWindow(control(pair_gs), left, 407, 208, 32, TRUE);
    MoveWindow(control(pair_ps), left, 446, 208, 32, TRUE);
    MoveWindow(control(session_menu), left, client_.bottom - 73, 208, 30, TRUE);
    MoveWindow(control(mission_briefing), left, client_.bottom - 112, 208, 30, TRUE);
}

void Desktop::update_controls() {
    const auto enable = [&](int id, bool on) {
        if (auto h = control(id)) EnableWindow(h, on);
    };
    enable(open_file, !playing());
    enable(save_file, !playing());
    if(auto save=control(save_file))SetWindowTextW(save, draft_campaign_path_.empty()||project_path_.empty()?L"Save as":L"Save");
    update_brush_menu();
    const auto brush = active_brush();
    const bool mission_playing = playing() && world().mission.has_value();
    const bool terrain_edit = !playing() && brush >= dirt && brush <= lower;
    const bool region_select = !playing() && brush == select_terrain;
    const bool stamp = !playing() && brush == stamp_terrain;
    enable(tool, !playing());
    enable(stroke_mode, terrain_edit);
    enable(stamp_size, terrain_edit && (active_stroke() == StrokeMode::freehand || active_stroke() == StrokeMode::line));
    enable(copy_region, region_select && selected_region_.has_value());
    enable(rotate_region, stamp && terrain_clipboard_.has_value());
    enable(mirror_region, stamp && terrain_clipboard_.has_value());
    for (const auto [control_id, shown] : {std::pair{copy_region, region_select}, std::pair{rotate_region, stamp},
             std::pair{mirror_region, stamp}, std::pair{stroke_mode, !region_select && !stamp && !mission_playing},
             std::pair{stamp_size, !region_select && !stamp && !mission_playing},
             std::pair{tool, !mission_playing}, std::pair{mission_briefing, mission_playing}})
        if (const auto child = control(control_id)) ShowWindow(child, shown ? SW_SHOWNA : SW_HIDE);
    enable(undo, !playing() && !undo_.empty());
    enable(redo, !playing() && !redo_.empty());
    enable(export_build, !playing());
    if (auto button=control(export_build))SetWindowTextW(button,draft_campaign_path_.empty()?L"Export game":L"Export level");
    enable(tool, !playing());
    const bool evacuation = !world().scene && !world().skirmish && world().objective == ObjectiveMode::evacuation;
    enable(game_workspace,!playing());
    if(auto widget=control(surface_browser)){
        MoveWindow(widget,viewport_.right+15,project_.skirmish||project_.scene?248:455,208,32,TRUE);
        ShowWindow(widget,!playing()&&!evacuation?SW_SHOWNA:SW_HIDE);
        auto title=surface_?widen(land::surface_name(surface_)):std::wstring(L"Terrain library");
        SetWindowTextW(widget,title.c_str());
    }
    if (auto button = control(skirmish_designer)) {
        SetWindowTextW(button, project_.scene ? L"Edit level objects" : project_.skirmish ? L"Edit bases and units" : L"Create RTS skirmish");
        MoveWindow(button, viewport_.right + 15, project_.skirmish||project_.scene ? 208 : 414, 208, 32, TRUE);
        ShowWindow(button, !playing() && !evacuation ? SW_SHOWNA : SW_HIDE);
    }
    enable(delay, evacuation && !playing());
    enable(apply_delay, evacuation && !playing());
    for (const auto id : {delay, apply_delay, pair_gp, pair_gs, pair_ps}) {
        const bool edit_control = id == delay || id == apply_delay;
        if (const auto widget = control(id)) ShowWindow(widget, evacuation && !(edit_control && playing()) ? SW_SHOWNA : SW_HIDE);
    }
    enable(project_menu, !playing());
    enable(session_menu, playing() || campaign_);
    ShowWindow(control(session_menu), playing() || campaign_ ? SW_SHOW : SW_HIDE);
    enable(pause, playing() && !multiplayer_);
    enable(step, playing() && paused_ && !multiplayer_);
    enable(restart, playing() && !multiplayer_ && (!campaign_ || !campaign_outcome_recorded_));
    enable(speed_toggle, playing() && !multiplayer_);
    const auto* state = snapshot();
    const bool has_control = !multiplayer_ ||
        (multiplayer_->is_host() && multiplayer_->room().phase() == net::Phase::running);
    const bool can_switch = evacuation && has_control && state && state->outcome == Outcome::playing &&
                            state->transfer_remaining == 0;
    enable(pair_gp, can_switch && state->feeds != charge_and_pump);
    enable(pair_gs, can_switch && state->feeds != charge_and_sentry);
    enable(pair_ps, can_switch && state->feeds != pump_and_sentry);
    if (control(play)) SetWindowTextW(control(play), playing() ? L"Stop test" : L"Playtest");
    SetWindowTextW(control(pause), paused_ ? L"Run" : L"Pause");
    SetWindowTextW(control(session_menu), multiplayer_ ? L"Multiplayer room" :
                    campaign_ && !playing() ? L"Main menu" : L"Session");
    SetWindowTextW(control(rain_toggle), rain_ ? L"Weather on" : L"Weather off");
    SetWindowTextW(control(speed_toggle), (L"Speed " + std::to_wstring(speed_) + L"x").c_str());
    if (control(delay) && GetFocus() != control(delay)) {
        SetWindowTextW(control(delay), std::to_wstring(project_.flood_ticks / ticks_per_second).c_str());
    }
}

void Desktop::paint(HDC dc) {
    std::string stamp_problem;
    HDC buffer = CreateCompatibleDC(dc);
    HBITMAP image = buffer ? CreateCompatibleBitmap(dc, client_.right, client_.bottom) : nullptr;
    HGDIOBJ original = image ? SelectObject(buffer, image) : nullptr;
    HDC draw = image ? buffer : dc;
    fill(draw, client_, panel_color);
    SetBkMode(draw, TRANSPARENT);
    SelectObject(draw, title_font_);
    const auto name = player_ ? widen(project_.title) : L"Switchyard Studio";
    RECT title_box{15, 12, client_.right - 250, 42};
    SetTextColor(draw, text_color);
    DrawTextW(draw, name.c_str(), -1, &title_box, DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(draw, font_);
    if (!player_) {
        RECT name_box{223, 16, client_.right - 242, 43};
        const bool unchanged = project_ == saved_project_ && authored_menu_ == saved_menu_ &&
                               look_ == saved_look_ && !sprites_dirty_;
        const auto project_title = widen(project_.title) + (unchanged ? L"" : L"  *");
        SetTextColor(draw, quiet_color);
        DrawTextW(draw, project_title.c_str(), -1, &name_box, DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    if(player_ || playing()) label(draw, client_.right - 221, 16, multiplayer_ ? L"LOCAL MULTIPLAYER"
          : playing() ? (player_ ? L"STANDALONE GAME" : L"LIVE PLAYTEST") : L"MAP AUTHORING", amber);
    fill(draw, {0, 87, client_.right, 88}, edge_color);
    if (viewport_.right > viewport_.left && viewport_.bottom > viewport_.top) {
        const auto before = Clock::now();
        const auto campaign_blocks = multiplayer_ ? multiplayer_->game().campaign_blocks() :
            session_ ? session_->campaign_blocks() : std::span<const Cell>{};
        const bool show_flood_region = !playing() && world().objective == ObjectiveMode::evacuation;
        const Snapshot preview{};
        view_.draw(draw, viewport_, world(), world().skirmish||world().scene ? &preview : snapshot(), camera_, hover_, selected_,
                   show_flood_region && !world().skirmish && !world().scene, rain_,
                   campaign_blocks, selected_units_);
        if (world().skirmish) draw_rts_overlay(draw, viewport_, world(), *world().skirmish, view_, camera_,&sprites_);
        if (world().scene) draw_scene(draw,viewport_,world(),*world().scene,view_,camera_);
        draw_selected_route(draw);
        if (selection_start_ && dragged(*selection_start_, selection_end_)) {
            const int saved = SaveDC(draw);
            if (saved) {
                IntersectClipRect(draw, viewport_.left, viewport_.top, viewport_.right, viewport_.bottom);
                auto box = selection_rect(*selection_start_, selection_end_);
                const auto border = CreateSolidBrush(RGB(191, 238, 204));
                if (border) { FrameRect(draw, &box, border); DeleteObject(border); }
                RestoreDC(draw, saved);
            }
        }
        if (painting_ && stroke_start_ && last_cell_) {
            view_.draw_brush_outline(draw, viewport_, world(), camera_, *stroke_start_, *last_cell_,
                                     active_brush() == select_terrain || active_stroke() == StrokeMode::rectangle);
        } else if (!playing() && active_brush() == select_terrain && selected_region_) {
            const auto [a, b] = *selected_region_;
            view_.draw_brush_outline(draw, viewport_, world(), camera_, a, b, true);
        } else if (!playing() && active_brush() == stamp_terrain && terrain_clipboard_ && hover_) {
            const Cell last{std::min(world().width - 1, hover_->x + terrain_clipboard_->width - 1),
                            std::min(world().height - 1, hover_->y + terrain_clipboard_->height - 1)};
            const bool allowed = can_paste_terrain(project_, *hover_, *terrain_clipboard_, stamp_problem);
            view_.draw_brush_outline(draw, viewport_, world(), camera_, *hover_, last, true, !allowed);
        }
        draw_timing_.sample(Clock::now() - before);
    }
    fill(draw, {viewport_.right, 88, viewport_.right + 1, viewport_.bottom}, edge_color);
    panel(draw);
    fill(draw, {0, client_.bottom - 29, client_.right, client_.bottom - 28}, edge_color);
    RECT footer{13, client_.bottom - 27, client_.right - 12, client_.bottom};
    std::wstring text = status_;
    if (!stamp_problem.empty()) text = widen(stamp_problem);
    if (text.empty()) {
        text = playing() ? L"Drag to select · Right-click to order · S to stop · Wheel to zoom"
                         : L"Middle-drag to pan · Wheel to zoom · Home to fit · F5 to playtest";
        if (!playing() && active_brush() == select_terrain)
            text = L"Drag a terrain rectangle · Ctrl+C copies it";
        else if (!playing() && active_brush() == stamp_terrain)
            text = terrain_clipboard_ ? L"Click to stamp terrain · R rotates · M mirrors · Esc exits"
                                       : L"Select a terrain region and copy it to create a stamp";
    }
    SetTextColor(draw, quiet_color);
    DrawTextW(draw, text.c_str(), -1, &footer, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (image) {
        BitBlt(dc, 0, 0, client_.right, client_.bottom, draw, 0, 0, SRCCOPY);
        SelectObject(buffer, original);
        DeleteObject(image);
    }
    if (buffer) DeleteDC(buffer);
}

void Desktop::panel(HDC dc) {
    const int left = viewport_.right + 15;
    if(world().scene) {
        auto& s=*world().scene;
        label(dc,left,110,widen(realm::name(s.mode)),amber);
        label(dc,left,308,L"LEVEL OBJECTS",green);
        label(dc,left,342,std::to_wstring(s.kinds.size())+L" types",text_color);
        label(dc,left,373,std::to_wstring(s.pieces.size())+L" placed objects",text_color);
        label(dc,left,398,std::to_wstring(s.rules.size())+L" story rules",text_color);
        label(dc,left,434,L"F2    Game workspace",amber);
        label(dc,left,464,L"F5    Play level",amber);
        return;
    }
    if (world().skirmish) {
        const auto& def = *world().skirmish;
        label(dc, left, 110, L"SKIRMISH   " + std::to_wstring(world().width) + L" × " + std::to_wstring(world().height), amber);
        label(dc, left, 310, L"PLAYER", green);
        label(dc, left, 333, widen(def.factions[0].name), text_color);
        label(dc, left, 359, L"RIVAL", danger);
        label(dc, left, 382, widen(def.factions[1].name), text_color);
        label(dc, left, 425, std::to_wstring(def.types.size()) + L" production types", text_color);
        label(dc, left, 447, std::to_wstring(def.deposits.size()) + L" ore deposits", text_color);
        label(dc, left, 478, def.fog ? L"Fog of war on" : L"Full map visibility", quiet_color);
        if (!player_) label(dc, left, 515, L"F5   Play skirmish", amber);
        return;
    }
    const auto* state = snapshot();
    const bool evacuation = world().objective == ObjectiveMode::evacuation;
    if (state && state->mission && world().mission &&
        (!multiplayer_ || multiplayer_->room().phase() == net::Phase::running)) {
        mission_panel(dc, left, *state);
        return;
    }
    if (multiplayer_) {
        const auto phase = multiplayer_->room().phase();
        label(dc, left, 109, L"LOCAL ROOM  /  LOOPBACK", amber);
        label(dc, left, 140, widen(multiplayer_->role()), text_color);
        const auto port = multiplayer_->room().port();
        label(dc, left, 164, L"127.0.0.1  ·  " + std::to_wstring(port), quiet_color);
        if (phase == net::Phase::connecting) label(dc, left, 192, L"Connecting to the host…", amber);
        else if (phase == net::Phase::lobby) {
            const auto members = multiplayer_->room().members();
            const auto ready = multiplayer_->room().ready_mask();
            const auto count = [](std::uint32_t set) {
                return (set & 1u) + ((set >> 1) & 1u) + ((set >> 2) & 1u);
            };
            label(dc, left, 192, std::to_wstring(count(ready)) + L" ready / " +
                  std::to_wstring(count(members)) + L" joined", amber);
            label(dc, left, 215, L"Use the room menu below.", quiet_color);
        } else if (phase == net::Phase::running) label(dc, left, 192, L"Shared simulation running", green);
        else label(dc, left, 192, L"Room disconnected", danger);
    } else if (!player_) {
        label(dc, left, 111, L"MAP  " + std::to_wstring(project_.width) + L" × " + std::to_wstring(project_.height), amber);
        if (evacuation) label(dc, left, 189, L"Flood delay in seconds", text_color);
    } else if (evacuation) {
        label(dc, left, 109, L"EVACUATION ORDER", amber);
        label(dc, left, 141, L"Keep the train intact.", text_color);
        label(dc, left, 163, L"Charge  " + clock_text(project_.charge_ticks) +
              L" before " + clock_text(project_.deadline_ticks), text_color);
        label(dc, left, 190, L"Two feeds. Three systems.", quiet_color);
        label(dc, left, 213, L"Choose which one goes dark.", quiet_color);
    } else {
        label(dc, left, 109, session_ && session_->has_campaign_rules() ? L"AUTHORED OBJECTIVE" :
            objective_name(world().objective), amber);
        label(dc, left, 144, session_ && session_->has_campaign_rules() ? L"Follow the mission briefing." :
            world().objective == ObjectiveMode::survival ? L"Keep your squad alive." : L"Defeat every enemy unit.", text_color);
        if (!(session_ && session_->has_campaign_rules())) {
            label(dc, left, 168, world().objective == ObjectiveMode::survival ? L"Hold until the timer ends." :
                                                                              L"Clear every incoming wave.", quiet_color);
        }
    }

    if (!evacuation) {
        tactical_panel(dc, left, state);
        return;
    }

    if (state) {
        label(dc, left, 260, L"BRIDGE OPENS IN   " + clock_text(world().deadline_ticks - state->tick), text_color);
        label(dc, left, 286, L"Train charge   " + clock_text(state->charge) + L" / " + clock_text(world().charge_ticks), text_color);
        fill(dc, {left, 314, left + 208, 321}, edge_color);
        const int charged = std::clamp(state->charge * 208 / std::max(1, world().charge_ticks), 0, 208);
        fill(dc, {left, 314, left + charged, 321}, green);
    } else {
        label(dc, left, 271, hover_ ? L"Cell " + std::to_wstring(hover_->x) + L", " + std::to_wstring(hover_->y)
                                   : L"Survey the yard", text_color);
        label(dc, left, 298, L"Cyan marks the flood region.", quiet_color);
    }

    label(dc, left, 339, L"POWER SWITCHBOARD", amber);
    const auto feeds = state ? state->feeds : project_.initial_feeds;
    int y = 496;
    for (auto [load, name] : std::initializer_list<std::pair<Load, const wchar_t*>>{
             {Load::gantry, L"Gantry"}, {Load::pump, L"Pumps"}, {Load::sentry, L"Sentry"}}) {
        const bool powered = (feeds & bit(load)) != 0;
        fill(dc, {left, y + 5, left + 8, y + 13}, powered ? green : edge_color);
        label(dc, left + 15, y, std::wstring(name) + (powered ? L"   Online" : L"   Off"), text_color);
        y += 24;
    }
    if (state) {
        const int second = (state->road_remaining + ticks_per_second - 1) / ticks_per_second;
        const auto road_text = std::wstring(state->flooded ? L"Low road flooded" : L"Low road dry");
        label(dc, left, y + 4, road_text + (second > 0 ? L"  ·  " + std::to_wstring(second) + L"s" : L""),
              state->flooded ? danger : text_color);
        if (state->transfer_remaining > 0) label(dc, left, y + 29, L"Power transfer in progress", amber);
        else if (state->outcome == Outcome::departed) label(dc, left, y + 29, L"Train departed safely", green);
        else if (state->outcome == Outcome::not_charged) label(dc, left, y + 29, L"Departure missed", danger);
        else if (state->outcome == Outcome::destroyed) label(dc, left, y + 29, L"Train destroyed", danger);
        else if (!activity_.empty()) label(dc, left, y + 29, activity_, quiet_color);
    }
    if (selected_) {
        if (state) {
            const auto item = std::find_if(state->units.begin(), state->units.end(),
                                           [&](const Unit& unit) { return unit.id == selected_; });
            if (item != state->units.end()) {
                label(dc, left, y + 62, actor_name(item->kind), amber);
                label(dc, left, y + 84, L"Integrity  " + std::to_wstring(item->hp) +
                    L" / " + std::to_wstring(item->max_hp) + (item->stalled ? L"  ·  Stalled" : L""), text_color);
            }
        } else {
            const auto item = std::find_if(project_.placements.begin(), project_.placements.end(),
                                            [&](const Placement& placement) { return placement.id == selected_; });
            if (item != project_.placements.end()) {
                label(dc, left, y + 62, actor_name(item->kind), amber);
                label(dc, left, y + 84, L"Delete removes placement", quiet_color);
            }
        }
    }
}

void Desktop::tactical_panel(HDC dc, int left, const Snapshot* state) {
    if (state) {
        label(dc, left, 261, L"TIME REMAINING   " + clock_text(world().deadline_ticks - state->tick), text_color);
        const auto count = [&](bool opponents) {
            return std::count_if(state->units.begin(), state->units.end(), [opponents](const Unit& unit) {
                return unit.hp > 0 && (opponents ? hostile(unit.kind) : friendly_mobile(unit.kind));
            });
        };
        label(dc, left, 294, L"Friendly mobile units  " + std::to_wstring(count(false)), text_color);
        label(dc, left, 320, L"Enemies on map  " + std::to_wstring(count(true)), text_color);
        switch (state->outcome) {
        case Outcome::departed: label(dc, left, 370, L"Mission complete", green); break;
        case Outcome::destroyed: label(dc, left, 370, L"Mission failed", danger); break;
        case Outcome::not_charged: label(dc, left, 370, L"Objective unresolved", danger); break;
        default:
            if (!activity_.empty()) label(dc, left, 370, activity_, amber);
            break;
        }
        const auto selected = std::find_if(state->units.begin(), state->units.end(),
            [&](const Unit& unit) { return selected_ == unit.id; });
        if (selected_units_.size() > 1) {
            label(dc, left, 426, std::to_wstring(selected_units_.size()) + L" units selected", amber);
            label(dc, left, 449, L"Ctrl+1–9 to assign a group", quiet_color);
        } else if (selected != state->units.end()) {
            label(dc, left, 426, actor_name(selected->kind), amber);
            label(dc, left, 449, L"Integrity  " + std::to_wstring(selected->hp) + L" / " +
                std::to_wstring(selected->max_hp), text_color);
            if (selected->stalled) label(dc, left, 474, L"Movement blocked", quiet_color);
        }
        return;
    }
    label(dc, left, 194, L"OBJECTIVE", amber);
    label(dc, left, 217, project_.mission ? L"Authored mission" : objective_name(project_.objective), text_color);
    label(dc, left, 244, project_.mission ? L"Edit in Mission editor." : L"Change in Mission settings.", quiet_color);
    label(dc, left, 277, hover_ ? L"Cell " + std::to_wstring(hover_->x) + L", " + std::to_wstring(hover_->y)
                               : L"Point at a tile to inspect it.", quiet_color);
    const auto selected = std::find_if(project_.placements.begin(), project_.placements.end(),
        [&](const Placement& placement) { return selected_ == placement.id; });
    if (selected != project_.placements.end()) {
        label(dc, left, 334, actor_name(selected->kind), amber);
        label(dc, left, 357, L"Delete removes placement", quiet_color);
    } else if (project_.placements.empty()) {
        label(dc, left, 334, L"No units placed yet.", text_color);
        label(dc, left, 357, L"Choose Place combat walker", quiet_color);
        label(dc, left, 379, L"to start a squad.", quiet_color);
    }
}

void Desktop::mission_panel(HDC dc, int left, const Snapshot& frame) {
    const auto& doc = *world().mission;
    const auto& progress = *frame.mission;
    const auto line = [&](int y, const std::wstring& text, COLORREF color) {
        RECT bounds{left, y, left + 209, y + 21};
        SetTextColor(dc, color);
        DrawTextW(dc, text.c_str(), -1, &bounds, DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    };
    line(109, L"MISSION OBJECTIVES", amber);
    if (frame.outcome == Outcome::playing)
        line(137, L"Remaining  " + clock_text(world().deadline_ticks - frame.tick), quiet_color);
    else line(137, frame.outcome == Outcome::departed ? L"Mission complete" : L"Mission failed",
              frame.outcome == Outcome::departed ? green : danger);
    int y = 172;
    const int bottom = static_cast<int>(client_.bottom);
    const bool power_controls = world().objective == ObjectiveMode::evacuation;
    const int limit = power_controls ? 323 : std::min(bottom - 243, 476);
    for (std::size_t i = 0; i < doc.objectives.size(); ++i) {
        const auto status = progress.objectives[i];
        if (status == MissionObjectiveStatus::hidden) continue;
        if (y > limit) { line(std::min(y, limit + 25), L"More in Mission briefing", quiet_color); break; }
        const auto color = status == MissionObjectiveStatus::complete ? green :
                           status == MissionObjectiveStatus::failed ? danger : text_color;
        line(y, widen(doc.objectives[i].title), color);
        line(y + 19, std::wstring(mission_status_label(status)) +
                         (doc.objectives[i].required ? L" · Primary" : L" · Optional"), quiet_color);
        y += 48;
    }
    if (y == 172) line(y, L"Awaiting orders", quiet_color);
    if (const auto* message = current_mission_message(doc, progress)) {
        const int top = power_controls ? 500 : std::max(250, y + 20);
        RECT bounds{left, top, left + 207, std::min(top + 79, bottom - 121)};
        SetTextColor(dc, amber);
        const auto converted = widen(message->text);
        DrawTextW(dc, converted.c_str(), -1, &bounds, DT_WORDBREAK | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    const auto unit = std::ranges::find(frame.units, selected_, &Unit::id);
    if (const auto* order = selected_route()) {
        const auto route = std::ranges::find(doc.routes, order->route, &MissionRoute::id);
        if (route != doc.routes.end()) {
            line(client_.bottom - 170, widen(route->name), text_color);
            line(client_.bottom - 148, order->finished ? L"Holding at destination" :
                L"Waypoint " + std::to_wstring(order->waypoint + 1) + L" / " + std::to_wstring(route->points.size()), quiet_color);
        }
    } else if (selected_units_.size() > 1) {
        line(client_.bottom - 170, std::to_wstring(selected_units_.size()) + L" units selected", text_color);
        line(client_.bottom - 148, L"Ctrl+1–9 to assign a group", quiet_color);
    } else if (unit != frame.units.end()) {
        line(client_.bottom - 170, actor_name(unit->kind), text_color);
        line(client_.bottom - 148, L"Integrity  " + std::to_wstring(unit->hp) + L" / " + std::to_wstring(unit->max_hp), quiet_color);
    }
}

const MissionRouteOrder* Desktop::selected_route() const {
    const auto* frame = snapshot();
    if (!frame || !frame->mission || !commandable(selected_)) return nullptr;
    const auto& orders = frame->mission->route_orders;
    const auto route = std::ranges::lower_bound(orders, selected_, {}, &MissionRouteOrder::actor);
    return route != orders.end() && route->actor == selected_ ? &*route : nullptr;
}

void Desktop::draw_selected_route(HDC dc) const {
    const auto* order = selected_route();
    if (!order || !world().mission) return;
    const auto& routes = world().mission->routes;
    const auto route = std::ranges::find(routes, order->route, &MissionRoute::id);
    if (route == routes.end() || order->waypoint >= route->points.size()) return;
    const auto& points = route->points;
    if (order->finished) {
        view_.draw_brush_outline(dc, viewport_, world(), camera_, points.back(), points.back(), true);
        return;
    }
    const auto& units = snapshot()->units;
    const auto unit = std::ranges::lower_bound(units, selected_, {}, &Unit::id);
    Cell from = unit->cell;
    for (std::size_t i = order->waypoint; i < points.size(); ++i) {
        view_.draw_brush_outline(dc, viewport_, world(), camera_, from, points[i], false);
        from = points[i];
    }
    if (route->loop && points.size() > 1)
        view_.draw_brush_outline(dc, viewport_, world(), camera_, points.back(), points.front(), false);
}

void Desktop::show_mission_briefing() {
    const auto* frame = snapshot();
    if (!world().mission || !frame || !frame->mission) return;
    const auto& doc = *world().mission;
    const auto& progress = *frame->mission;
    std::wstring details = widen(doc.briefing);
    for (std::size_t i = 0; i < doc.objectives.size(); ++i) {
        if (progress.objectives[i] == MissionObjectiveStatus::hidden) continue;
        const auto& objective = doc.objectives[i];
        if (!details.empty()) details += L"\n\n";
        details += widen(objective.title) + L" · " + mission_status_label(progress.objectives[i]);
        if (!objective.required) details += L" · Optional";
        if (!objective.description.empty()) details += L"\n" + widen(objective.description);
    }
    if (details.empty()) details = L"Awaiting mission orders.";
    const bool was_paused = paused_;
    if (!multiplayer_) paused_ = true;
    MessageBoxW(hwnd_, details.c_str(), L"Mission briefing", MB_OK | MB_ICONINFORMATION);
    paused_ = was_paused;
    previous_ = Clock::now();
}

void Desktop::draw_button(const DRAWITEMSTRUCT& button) {
    const bool disabled = (button.itemState & ODS_DISABLED) != 0;
    const bool pressed = (button.itemState & ODS_SELECTED) != 0;
    const bool primary = button.CtlID == play || button.CtlID == export_build;
    RECT outer = button.rcItem;
    fill(button.hDC, outer, primary && !disabled ? RGB(127, 102, 62) : edge_color);
    InflateRect(&outer, -1, -1);
    const auto surface = disabled ? RGB(26, 35, 42)
        : pressed ? RGB(63, 74, 80) : primary ? RGB(63, 51, 37) : RGB(40, 52, 60);
    fill(button.hDC, outer, surface);
    SetBkMode(button.hDC, TRANSPARENT);
    SetTextColor(button.hDC, disabled ? RGB(126, 143, 150) : primary ? amber : text_color);
    auto original = SelectObject(button.hDC, font_);
    wchar_t caption[96]{};
    GetWindowTextW(button.hwndItem, caption, static_cast<int>(std::size(caption)));
    DrawTextW(button.hDC, caption, -1, &outer, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    if ((button.itemState & ODS_FOCUS) != 0) {
        InflateRect(&outer, -3, -3);
        DrawFocusRect(button.hDC, &outer);
    }
    SelectObject(button.hDC, original);
}

void Desktop::start(bool paused) {
    std::string error;
    if (campaign_) {
        if (active_campaign_mission_.empty()) { begin_campaign(false); return; }
        CampaignProject assets;
        std::unique_ptr<Session> staged;
        if (!open_campaign_game(*campaign_, campaign_root_, active_campaign_mission_, assets, staged, error)) {
            status_ = widen(error);
            return;
        }
        session_ = std::move(staged);
        campaign_outcome_recorded_ = false;
        if (!session_) { begin_campaign(true); return; }
    } else if (project_.scene) {
        run_scene();
        return;
    } else if (project_.skirmish) {
        run_skirmish();
        return;
    } else if (!validate(project_, error)) {
        status_ = widen(error);
        return;
    } else {
        session_ = std::make_unique<Session>(project_);
    }
    reset_session_ui(paused);
}

void Desktop::run_scene() {
    std::string error;
    if (!validate(project_,error)) {status_=widen(error);return;}
    if (skirmish_trial_) {
        auto& [orders,report]=*skirmish_trial_;
        std::ifstream in(orders);std::ofstream out(report,std::ios::binary);
        const bool ok=in&&out&&realm::trial(project_,in,out,error);
        if(!ok)out<<error;
        out.close();
        trial_result_=ok&&out?0:9;
        return;
    }
    play_scene(hwnd_,project_,look_);
}

void Desktop::run_skirmish() {
    std::string error;
    if (!validate(project_, error)) { status_ = widen(error); return; }
    if (skirmish_trial_) {
        auto& [orders, report] = *skirmish_trial_;
        std::ifstream in(orders);
        std::ofstream out(report, std::ios::binary);
        const bool ok = in && out && rts::run_trial(project_, in, out, error);
        if (!ok) out << "error=" << error << '\n';
        out.close();
        trial_result_ = ok && out ? 0 : 9;
        return;
    }
    play_rts(hwnd_, project_, look_, sprites_, *project_.skirmish);
}

int Desktop::prove_mission(const fs::path& orders, const fs::path& report) {
    if (project_.skirmish || project_.scene) {
        skirmish_trial_.emplace(orders, report);
        if (player_) start(false);
        else command(play);
        return trial_result_;
    }
    if (player_) start(false); // Single player
    else command(play); // F5
    std::ifstream input(orders, std::ios::binary);
    std::ofstream output(report, std::ios::binary);
    if (!output) return 9;
    if (!input || !session_) {
        output << "error=" << (!input ? "Cannot open mission test orders." : "Cannot start mission session.") << '\n';
        return 9;
    }
    std::string error;
    if (!run_mission_playtest(*session_, input, output, error)) {
        output << "error=" << error << '\n';
        return 9;
    }
    output.close();
    return output.good() ? 0 : 9;
}

void Desktop::reset_session_ui(bool paused) {
    multiplayer_.reset();
    paused_ = paused;
    reset_selection();
    previous_ = Clock::now();
    accumulated_ = {};
    status_.clear();
    activity_.clear();
    trace_.clear();
    tick_timing_ = {};
    net_timing_ = {};
}

void Desktop::start_network(bool host) {
    if (project_.skirmish) {
        if(campaign_){status_=L"Open a standalone skirmish for a duel.";return;}
        if(auto address=ask_address(hwnd_))
            play_rts(hwnd_,project_,look_,sprites_,*project_.skirmish,host?1:2,*address);
        return;
    }
    if (campaign_) {
        status_ = L"This campaign uses the single-player runtime.";
        return;
    }
    std::string error;
    if (!validate(project_, error)) {
        status_ = widen(error);
        return;
    }
    auto pending = std::make_unique<MultiSession>(project_);
    if (!(host ? pending->host() : pending->join())) {
        status_ = widen(pending->error());
        return;
    }
    multiplayer_ = std::move(pending);
    session_.reset();
    paused_ = false;
    speed_ = 1;
    previous_ = Clock::now();
    accumulated_ = {};
    reset_selection();
    activity_.clear();
    trace_.clear();
    tick_timing_ = {};
    net_timing_ = {};
    status_ = host ? L"Room open. Join from a second copy of this build." : L"Joining the local room.";
}

bool Desktop::send_order(OrderType action, std::uint32_t actor, std::uint32_t target, Cell destination) {
    if (!multiplayer_) return session_ && session_->apply({snapshot()->tick, action, actor, target, destination});
    if (destination.x < 0 || destination.y < 0) return false;
    constexpr net::Action types[]{net::Action::feeds, net::Action::move, net::Action::attack,
                                         net::Action::repair, net::Action::stop};
    if (static_cast<unsigned>(action) >= std::size(types)) return false;
    return multiplayer_->submit({types[static_cast<unsigned>(action)], actor, target,
        static_cast<std::uint32_t>(destination.x), static_cast<std::uint32_t>(destination.y)});
}

void Desktop::play_events() {
    for (const auto& event : snapshot()->events) {
        sound_.play(event.kind);
        if (event.kind != EventKind::shot) {
            if (trace_.size() == 128) trace_.erase(trace_.begin());
            trace_.push_back(event);
        }
        switch (event.kind) {
        case EventKind::flooded: activity_ = L"Low road went under"; break;
        case EventKind::drained: activity_ = L"Road reopened"; break;
        case EventKind::wave: activity_ = L"Raiders sighted"; break;
        case EventKind::destroyed:
            std::erase(selected_units_, event.actor);
            if (selected_ == event.actor) selected_ = selected_units_.empty() ? 0 : selected_units_.front();
            break;
        case EventKind::outcome:
            update_controls();
            if (player_ && !multiplayer_) PostMessageW(hwnd_, WM_APP + 2, 0, 0);
            break;
        default: break;
        }
    }
}

void Desktop::show_diagnostics() {
    std::wstring report = L"Viewport  —  " + draw_timing_.summary() + L"\n"
        L"Simulation  —  " + tick_timing_.summary() + L"\n"
        L"Network and client replay  —  " + net_timing_.summary() + L"\n";
    if (const auto* state = snapshot()) {
        report += L"\nTick " + std::to_wstring(state->tick) + L"  ·  "
            + std::to_wstring(state->units.size()) + L" unit records\n";
    }
    if (!trace_.empty()) {
        constexpr const wchar_t* events[]{
            L"Power transfer ordered", L"Power transfer complete", L"Road flooded", L"Road drained",
            L"Wave spawned", L"Shot", L"Unit destroyed", L"Mission resolved",
            L"Trigger fired", L"Objective updated", L"Mission message", L"Route completed"
        };
        report += L"\nRecent world events\n";
        for (std::size_t i = trace_.size() > 10 ? trace_.size() - 10 : 0; i < trace_.size(); ++i) {
            const auto& event = trace_[i];
            report += clock_text(event.tick) + L"  " + events[static_cast<std::size_t>(event.kind)];
            if (event.actor) report += L" · #" + std::to_wstring(event.actor);
            report += L"\n";
        }
    }
    MessageBoxW(hwnd_, report.c_str(), L"Playtest diagnostics", MB_OK | MB_ICONINFORMATION);
}

void Desktop::advance() {
    const auto now = Clock::now();
    const int before_poll = playing() ? snapshot()->tick : 0;
    if (multiplayer_) {
        const auto before_network = Clock::now();
        const auto phase_before = multiplayer_->room().phase();
        if (!multiplayer_->poll()) status_ = widen(multiplayer_->error());
        net_timing_.sample(Clock::now() - before_network);
        if (phase_before != multiplayer_->room().phase()) update_controls();
        if (snapshot()->tick != before_poll) play_events();
        if (!multiplayer_->is_host() || multiplayer_->room().phase() != net::Phase::running) {
            previous_ = now;
            update_controls();
            refresh();
            return;
        }
    }
    if (playing() && (!paused_ || multiplayer_) && snapshot()->outcome == Outcome::playing) {
        const auto elapsed = std::min(now - previous_, Clock::duration(std::chrono::milliseconds(250)));
        accumulated_ += elapsed * speed_;
        constexpr auto interval = std::chrono::milliseconds(1000 / ticks_per_second);
        while (accumulated_ >= interval && snapshot()->outcome == Outcome::playing) {
            accumulated_ -= interval;
            const auto previous_feeds = snapshot()->feeds;
            const auto previous_transfer = snapshot()->transfer_remaining;
            const auto before_tick = Clock::now();
            if (multiplayer_) {
                if (!multiplayer_->advance()) {
                    if (!multiplayer_->error().empty()) status_ = widen(multiplayer_->error());
                    break;
                }
            } else {
                session_->step();
            }
            tick_timing_.sample(Clock::now() - before_tick);
            if (snapshot()->feeds != previous_feeds || (previous_transfer && !snapshot()->transfer_remaining)) {
                update_controls();
            }
            play_events();
        }
        refresh();
    }
    previous_ = now;
}

void Desktop::remember() {
    if (undo_.size() == 48) undo_.erase(undo_.begin());
    undo_.push_back(project_);
    redo_.clear();
}

void Desktop::update_brush_menu() {
    const auto combo = control(tool);
    const bool rts = project_.skirmish.has_value()||project_.scene.has_value();
    if (!combo || brush_menu_rts_ == rts) return;
    brush_menu_rts_ = rts;
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    constexpr const wchar_t* names[] = {L"Select placement", L"Move selected placement", L"Select terrain region",
        L"Paste terrain stamp", L"Paint dirt", L"Paint road", L"Paint rail", L"Paint concrete",
        L"Paint vegetation", L"Paint water", L"Mark flood region", L"Clear flood region", L"Raise cell", L"Lower cell"};
    const auto append = [&](const wchar_t* name) {
        SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
    };
    if (rts) {
        for (const auto id : base_brushes) append(id == select_actor ? L"Inspect cell" : names[id]);
    } else {
        for (const auto* name : names) append(name);
        for (std::size_t i = 0; i < actor_count; ++i)
            append((L"Place " + std::wstring(actor_name(static_cast<Actor>(i)))).c_str());
    }
    choose_brush(select_actor);
}

void Desktop::choose_brush(Brush brush) {
    const auto slot = brush_menu_rts_.value_or(false)
        ? std::ranges::find(base_brushes, brush) - std::begin(base_brushes) : static_cast<int>(brush);
    SendDlgItemMessageW(hwnd_, tool, CB_SETCURSEL, slot, 0);
}

int Desktop::active_brush() const {
    const auto slot = static_cast<int>(SendDlgItemMessageW(hwnd_, tool, CB_GETCURSEL, 0, 0));
    if (!brush_menu_rts_.value_or(false)) return slot;
    return slot >= 0 && slot < static_cast<int>(std::size(base_brushes)) ? base_brushes[slot] : select_actor;
}

StrokeMode Desktop::active_stroke() const {
    return static_cast<StrokeMode>(SendDlgItemMessageW(hwnd_, stroke_mode, CB_GETCURSEL, 0, 0));
}

void Desktop::reset_camera() {
    camera_ = {};
    const auto& project = world();
    if (std::max(project.width, project.height) <= 64) return;
    if (player_) {
        const auto first = std::ranges::find_if(project.placements, [](const Placement& item) { return friendly_mobile(item.kind); });
        if (first != project.placements.end()) {
            view_.center_cell(viewport_, project, camera_, first->cell);
            return;
        }
    }
    view_.fit_map(viewport_, project, camera_);
}

void Desktop::edit(POINT point) {
    const auto brush = active_brush();
    if ((project_.skirmish || project_.scene) && (brush == select_actor || brush == move_actor || brush >= place_first)) {
        if (const auto cell = view_.pick(viewport_, project_, camera_, point)) {
            status_ = L"Cell " + std::to_wstring(cell->x) + L", " + std::to_wstring(cell->y) +
                      (project_.scene?L"    ·    Edit level objects to change placement and story rules.":L"    ·    Edit bases and units to change starting forces and ore.");
        }
        return;
    }
    if (brush == stamp_terrain) return;
    if (brush == select_actor) {
        selected_ = view_.pick_unit(viewport_, project_, nullptr, camera_, point);
        return;
    }
    const auto cell = view_.pick(viewport_, project_, camera_, point);
    if (!cell || cell == last_cell_) return;
    if (brush == select_terrain) {
        if (!stroke_start_) stroke_start_ = cell;
    } else if (brush < dirt || brush > lower) {
        paint_cell(*cell, brush);
    } else {
        switch (active_stroke()) {
        case StrokeMode::freehand:
            if (last_cell_) {
                for (const auto step : map_line(*last_cell_, *cell)) stamp(step, brush);
            } else {
                stamp(*cell, brush);
            }
            break;
        case StrokeMode::line:
        case StrokeMode::rectangle:
            if (!stroke_start_) stroke_start_ = cell;
            break;
        case StrokeMode::fill:
            if (!last_cell_)
                for (const auto target : contiguous_terrain(project_, *cell)) paint_cell(target, brush);
            break;
        }
    }
    last_cell_ = cell;
}

void Desktop::stamp(Cell center, int brush) {
    constexpr int radii[]{0, 1, 2, 4};
    const auto size = SendDlgItemMessageW(hwnd_, stamp_size, CB_GETCURSEL, 0, 0);
    const int radius = size >= 0 && size < static_cast<INT_PTR>(std::size(radii)) ? radii[size] : 0;
    for (int y = std::max(0, center.y - radius); y <= std::min(project_.height - 1, center.y + radius); ++y)
        for (int x = std::max(0, center.x - radius); x <= std::min(project_.width - 1, center.x + radius); ++x)
            paint_cell({x, y}, brush);
}

void Desktop::finish_stroke() {
    if (!stroke_start_ || !last_cell_) return;
    const auto brush = active_brush();
    if (brush == select_terrain) {
        selected_region_ = std::pair{*stroke_start_, *last_cell_};
    } else if (active_stroke() == StrokeMode::line) {
        for (const auto cell : map_line(*stroke_start_, *last_cell_)) stamp(cell, brush);
    } else if (active_stroke() == StrokeMode::rectangle) {
        for (const auto cell : map_rectangle(*stroke_start_, *last_cell_)) paint_cell(cell, brush);
    }
    stroke_start_.reset();
}

void Desktop::use_terrain_stamp(Cell origin) {
    if (!terrain_clipboard_) return;
    auto draft = project_;
    std::string error;
    if (!paste_terrain(draft, origin, *terrain_clipboard_, error)) {
        status_ = widen(error);
        return;
    }
    if (draft.terrain == project_.terrain) {
        status_ = L"The destination already matches the stamp.";
        return;
    }
    remember();
    project_ = std::move(draft);
    status_ = L"Terrain stamp placed. Undo removes the full stamp.";
}

void Desktop::paint_cell(Cell cell, int brush) {
    const auto slot = project_.index(cell);
    if (slot >= painted_.size() || painted_[slot]) return;
    painted_[slot] = true;
    if (brush >= place_first || brush == move_actor) {
        if (dirty_stroke_ || project_.terrain[slot].tile == Tile::water) return;
        if (std::any_of(project_.placements.begin(), project_.placements.end(),
                        [&](const Placement& placement) { return placement.cell == cell; })) return;
        if (brush == move_actor) {
            const auto item = std::find_if(project_.placements.begin(), project_.placements.end(),
                                            [&](const Placement& placement) { return placement.id == selected_; });
            if (item == project_.placements.end()) { status_ = L"Select a placement first."; return; }
            remember();
            item->cell = cell;
            dirty_stroke_ = true;
            status_ = L"Placement moved.";
            return;
        }
        const auto index = static_cast<std::size_t>(brush - place_first);
        if (index >= actor_count) return;
        const auto kind = static_cast<Actor>(index);
        if (kind == Actor::train &&
            std::any_of(project_.placements.begin(), project_.placements.end(),
                        [](const Placement& item) { return item.kind == Actor::train; })) {
            status_ = L"Select the existing train to reposition it.";
            return;
        }
        if (project_.placements.size() >= max_placements) {
            status_ = L"The map has reached its placement limit.";
            return;
        }
        std::uint32_t id{};
        std::string error;
        auto draft = project_;
        if (!allocate_actor_id(draft, id, error)) {
            status_ = widen(error);
            return;
        }
        remember();
        draft.placements.push_back({id, kind, cell});
        project_ = std::move(draft);
        dirty_stroke_ = true;
        selected_ = id;
        return;
    }
    auto& terrain = project_.terrain[slot];
    Terrain next = terrain;
    switch (brush) {
    case dirt: next.tile = Tile::dirt; break;
    case road: next.tile = Tile::road; break;
    case rail: next.tile = Tile::rail; break;
    case concrete: next.tile = Tile::concrete; break;
    case grass: next.tile = Tile::grass; break;
    case water:
        if (water_exclusions_.empty()) {
            water_exclusions_.assign(project_.terrain.size(), false);
            for (const auto& item : project_.placements) water_exclusions_[project_.index(item.cell)] = true;
            for (const auto& item : project_.waves) water_exclusions_[project_.index(item.entry)] = true;
            for (const auto marker : mission_landmarks(project_)) water_exclusions_[project_.index(marker)] = true;
        }
        if (water_exclusions_[slot]) {
            status_ = L"Move objects, waypoints and ore deposits before painting water.";
            return;
        }
        next.tile = Tile::water;
        next.low_road = false;
        break;
    case flood:
        if (terrain.tile != Tile::water) next.low_road = true;
        break;
    case drain_region:
        next.low_road = false;
        break;
    case raise: next.elevation = std::min<std::uint8_t>(static_cast<std::uint8_t>(terrain.elevation + 1), 7); break;
    case lower: if (next.elevation) --next.elevation; break;
    default: return;
    }
    if(brush>=dirt&&brush<=water){
        if(next.tile!=Tile::water && terrain.tile==Tile::water && project_.skirmish){
            for(auto& a:project_.skirmish->starts)if(a.cell==cell){
                auto* kind=rts::find_type(*project_.skirmish,a.type);
                if(kind&&rts::is_naval(kind->behavior)){status_=L"Move the ship to another water cell first.";return;}
            }
        }
        next.surface=surface_ && land::surface_tile(surface_)==next.tile ? std::uint16_t(surface_):0;
    }
    if (next != terrain) {
        if (!dirty_stroke_) {
            remember();
            dirty_stroke_ = true;
        }
        terrain = next;
    }
}

bool Desktop::commandable(std::uint32_t id) const {
    const auto* frame = snapshot();
    if (!frame || (multiplayer_ && !multiplayer_->owns(id))) return false;
    const auto unit = std::ranges::lower_bound(frame->units, id, {}, &Unit::id);
    return unit != frame->units.end() && unit->id == id && unit->hp > 0 && friendly_mobile(unit->kind);
}

void Desktop::reset_selection() {
    selected_ = 0;
    selected_units_.clear();
    for (auto& group : control_groups_) group.clear();
    selection_start_.reset();
}

void Desktop::set_play_selection(std::span<const std::uint32_t> ids, bool add) {
    if (!add) selected_units_.clear();
    std::erase_if(selected_units_, [&](std::uint32_t id) { return !commandable(id); });
    for (auto id : ids) {
        if (selected_units_.size() == max_control_group) break;
        if (commandable(id) && std::ranges::find(selected_units_, id) == selected_units_.end())
            selected_units_.push_back(id);
    }
    std::ranges::sort(selected_units_);
    selected_ = selected_units_.empty() ? 0 : selected_units_.front();
}

void Desktop::finish_selection(POINT point) {
    if (!selection_start_ || !playing()) return;
    const auto from = *selection_start_;
    selection_start_.reset();
    if (dragged(from, point)) {
        const auto ids = view_.units_in_box(viewport_, world(), *snapshot(), camera_, selection_rect(from, point));
        set_play_selection(ids, additive_selection_);
        return;
    }
    const auto actor = view_.pick_unit(viewport_, world(), snapshot(), camera_, point);
    if (additive_selection_ && std::erase(selected_units_, actor)) set_play_selection({}, true);
    else set_play_selection(std::span{&actor, 1}, additive_selection_);
    if (!additive_selection_ && selected_units_.empty()) selected_ = actor;
}

bool Desktop::can_queue_group(std::size_t count) {
    if (!multiplayer_) return true;
    const auto& room = multiplayer_->room();
    if (room.phase() != net::Phase::running) { status_ = L"Start the match to issue orders."; return false; }
    if (room.pending(room.player()) + count > net::max_queued_commands) {
        status_ = L"The command queue is full. Let the match process the earlier orders.";
        return false;
    }
    return true;
}

void Desktop::stop_selection() {
    std::erase_if(selected_units_, [&](auto id) { return !commandable(id); });
    if (can_queue_group(selected_units_.size())) {
        std::size_t confirmed = 0;
        for (auto id : selected_units_) confirmed += send_order(OrderType::stop, id, 0);
        if (confirmed) status_ = L"Stop ordered for " + std::to_wstring(confirmed) + L" units.";
    }
    refresh();
}

void Desktop::walk_order(POINT point) {
    if (!playing() || selected_units_.empty()) return;
    std::erase_if(selected_units_, [&](auto id) { return !commandable(id); });
    if (selected_units_.empty()) return;
    const auto* frame = snapshot();
    const auto id = view_.pick_unit(viewport_, world(), frame, camera_, point);
    const auto target = std::ranges::find(frame->units, id, &Unit::id);
    std::vector<RecordedOrder> commands;
    bool move = true;
    if (target != frame->units.end() && target->hp > 0) {
        const bool enemy = hostile(target->kind);
        const bool repairable = friendly_mobile(target->kind) || target->kind == Actor::train;
        for (auto actor : selected_units_) {
            if (actor == id) continue;
            const auto unit = std::ranges::lower_bound(frame->units, actor, {}, &Unit::id);
            if (enemy && unit->kind != Actor::crawler) commands.push_back({0, OrderType::attack, actor, id});
            else if (repairable && unit->kind == Actor::crawler) commands.push_back({0, OrderType::repair, actor, id});
        }
        move = !enemy && commands.empty();
    }
    if (move) {
        if (const auto cell = view_.pick(viewport_, world(), camera_, point)) {
            if (selected_units_.size() == 1) commands.push_back({0, OrderType::move, selected_units_.front(), 0, *cell});
            else {
                const auto closed = multiplayer_ ? multiplayer_->game().campaign_blocks() : session_->campaign_blocks();
                for (const auto& order : plan_group_move(world(), *frame, selected_units_, *cell, closed))
                    commands.push_back({0, OrderType::move, order.actor, 0, order.destination});
            }
        }
    }
    if (can_queue_group(commands.size())) {
        std::size_t accepted = 0;
        for (const auto& order : commands) accepted += send_order(order.type, order.actor, order.target, order.destination);
        status_ = accepted ? L"Orders issued to " + std::to_wstring(accepted) + L" units." : L"No order available for this target.";
    }
    refresh();
}

bool Desktop::file_dialog(bool save,fs::path fixed) {
    if (!save && fixed.empty() && !allow_project_replacement()) return false;
    wchar_t path[4096]{};
    if (!project_path_.empty()) wcsncpy_s(path, project_path_.c_str(), _TRUNCATE);
    else if (save) wcscpy_s(path, L"Untitled.syd");
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = hwnd_;
    dialog.lpstrFilter = L"Switchyard projects (*.syd)\0*.syd\0All files\0*.*\0";
    dialog.lpstrFile = path;
    dialog.nMaxFile = static_cast<DWORD>(std::size(path));
    dialog.lpstrDefExt = L"syd";
    dialog.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    if(!fixed.empty())wcsncpy_s(path,fixed.c_str(),_TRUNCATE);
    else if (!(save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog))) return false;
    std::string error;
    if (save) {
        if (!save_project(project_, path, error)) {
            status_ = widen(error);
            return false;
        }
        if (!save_menu(menu_sidecar(path), authored_menu_, error)) {
            status_ = L"Project saved. Menu was not saved. " + widen(error);
            return false;
        }
        if (!save_sprites(sprite_sidecar(path), sprites_, error)) {
            status_ = L"Project saved. Sprite bank was not saved. " + widen(error);
            return false;
        }
        if (!save_look(look_sidecar(path), look_, error)) {
            status_ = L"Project saved. The look profile was not saved. " + widen(error);
            return false;
        }
    } else {
        if (!load_project(path, project_, error)) {
            status_ = widen(error);
            return false;
        }
        undo_.clear();
        redo_.clear();
        reset_camera();
        selected_ = 0;
        selected_region_.reset();
        hover_.reset();
    }
    saved_project_ = project_;
    project_path_ = path;
    status_ = (save ? L"Saved " : L"Opened ") + project_path_.wstring();
    if (!save) {
        load_authored_menu();
        load_authored_sprites();
        load_authored_look();
    }
    saved_menu_ = authored_menu_;
    sprites_dirty_ = false;
    saved_look_ = look_;
    return true;
}

void Desktop::load_authored_menu() {
    authored_menu_ = default_menu(project_.title);
    if (project_path_.empty()) return;
    const auto file = menu_sidecar(project_path_);
    std::error_code ec;
    if (!fs::exists(file, ec)) return;
    std::string error;
    if (!load_menu(file, authored_menu_, error)) status_ = L"Using the default menu. " + widen(error);
}

void Desktop::load_authored_sprites() {
    sprites_ = {};
    if (project_path_.empty()) return;
    const auto file = sprite_sidecar(project_path_);
    std::error_code ec;
    if (!fs::exists(file, ec)) return;
    std::string error;
    if (!load_sprites(file, sprites_, error)) status_ = L"Using the built-in sprites. " + widen(error);
}

void Desktop::load_authored_look() {
    look_ = default_project_look(project_);
    if (project_path_.empty()) return;
    const auto file = look_sidecar(project_path_);
    std::error_code ec;
    if (!fs::exists(file, ec)) return;
    std::string error;
    if (!load_look(file, look_, error)) status_ = L"Using the default scene look. " + widen(error);
}

bool Desktop::allow_project_replacement() {
    if (player_ || (project_ == saved_project_ && authored_menu_ == saved_menu_ &&
                    look_ == saved_look_ && !sprites_dirty_)) return true;
    const auto answer = MessageBoxW(hwnd_, L"Save the current project before closing it?",
                                   L"Project has unsaved edits", MB_YESNOCANCEL | MB_ICONQUESTION);
    return answer == IDNO || (answer == IDYES && file_dialog(true,draft_campaign_path_.empty()?fs::path{}:project_path_));
}

void Desktop::publish(ExportKind kind) {
    const auto base = project_path_.empty() ? binary_directory() : project_path_.parent_path();
    const auto exports = base / L"exports";
    std::error_code ec;
    fs::create_directories(exports, ec);
    if (ec) {
        status_ = L"Cannot create an export folder. Save the project in a writable folder and export again.";
        return;
    }
    auto slug = widen(project_.title);
    for (auto& letter : slug) {
        if (letter <= L' ' || std::wstring_view(L"<>:\"/\\|?*").find(letter) != std::wstring_view::npos) letter = L'-';
    }
    if (slug.size() > 50) slug.resize(50);
    auto destination_for = [&](int version) {
        const auto name = slug + (kind == ExportKind::coop ? L"-coop-" : L"-build-") + std::to_wstring(version);
        return exports / (name + (kind == ExportKind::archive ? L".zip" : L""));
    };
    auto destination = destination_for(1);
    for (int n = 2; fs::exists(destination, ec) && n <= 999; ++n) destination = destination_for(n);
    std::string error;
    const auto binaries = binary_directory();
    const auto player = binaries / L"Game.exe";
    const auto* look = look_ == default_project_look(project_) ? nullptr : &look_;
    bool built = false;
    if (kind == ExportKind::archive) built = export_zip(project_, player, destination, error, &authored_menu_, &sprites_, look);
    else if (kind == ExportKind::folder) built = export_game(project_, player, destination, error, &authored_menu_, &sprites_, look);
    else built = stage_playtest(project_, player, binaries / L"SwitchyardServer.exe", destination,
                                error, &authored_menu_, &sprites_, look);
    if (!built) {
        status_ = widen(error);
        return;
    }
    status_ = L"Exported " + destination.wstring();
    const auto message = destination.wstring() + L"\n\nOpen the release folder?";
    if (MessageBoxW(hwnd_, message.c_str(), L"Windows build ready", MB_YESNO | MB_ICONINFORMATION) == IDYES) {
        const auto folder = kind == ExportKind::archive ? exports : destination;
        ShellExecuteW(hwnd_, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

void Desktop::show_menu(int button) {
    auto menu = CreatePopupMenu();
    if (!menu) return;
    if (button == project_menu) {
        AppendMenuW(menu,MF_STRING,game_workspace,L"Game workspace\tF2");
        AppendMenuW(menu,MF_STRING,surface_browser,L"Terrain library...");
        AppendMenuW(menu, MF_STRING, new_blank, L"New blank map");
        AppendMenuW(menu, MF_STRING, new_frontier, L"New base-building RTS — Dust Meridian");
        AppendMenuW(menu, MF_STRING, skirmish_designer, project_.scene?L"Level objects...":L"Skirmish designer...");
        AppendMenuW(menu, MF_STRING, resize_world, L"Resize map...");
        AppendMenuW(menu, (terrain_clipboard_ ? MF_STRING : MF_STRING | MF_GRAYED), paste_region, L"Paste terrain stamp\tCtrl+V");
        AppendMenuW(menu, MF_STRING, new_mesa, L"New from Copper Mesa");
        AppendMenuW(menu, MF_STRING, new_pass, L"New from White Pass");
        AppendMenuW(menu, MF_STRING, new_valley, L"New from Juniper Valley");
        AppendMenuW(menu, MF_STRING, new_relay, L"New Relay Crossing mission...");
        AppendMenuW(menu, MF_STRING, new_escort, L"New Canyon Escort mission...");
        AppendMenuW(menu, MF_STRING, new_brinehook, L"New from Brinehook");
        AppendMenuW(menu, MF_STRING, new_signal_hill, L"New from Signal Hill");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        const UINT tactics = project_.skirmish||project_.scene ? MF_STRING | MF_GRAYED : MF_STRING;
        AppendMenuW(menu, tactics, mission_designer, L"Mission editor...");
        AppendMenuW(menu, project_.scene?MF_GRAYED:MF_STRING, mission_settings, L"Mission settings and waves...");
        AppendMenuW(menu, MF_STRING, campaign_workshop, L"Campaign designer...");
        AppendMenuW(menu, tactics, unit_workshop, L"Unit workshop...");
        AppendMenuW(menu, MF_STRING, sprite_workshop, L"Sprite workbench...");
        AppendMenuW(menu, MF_STRING, look_workshop, L"Scene look and weather...");
        AppendMenuW(menu, MF_STRING, menu_workshop, L"Menu designer...");
        AppendMenuW(menu, MF_STRING, rule_workshop, L"Rule workbench...");
        AppendMenuW(menu, MF_STRING, strategy_lab, L"Iron Basin strategy lab...");
        AppendMenuW(menu, MF_STRING, export_archive, L"Export Windows ZIP");
        AppendMenuW(menu, tactics, export_coop_kit, L"Export client and server kit");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, project_.scene?MF_GRAYED:MF_STRING, network_host, project_.skirmish?L"Host duel...":L"Host local playtest");
        AppendMenuW(menu, project_.scene?MF_GRAYED:MF_STRING, network_join,project_.skirmish?L"Join duel...":L"Join local playtest");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, load_plugin, L"Load editor plugin...");
        const auto commands = plugins_.commands();
        if (!commands.empty()) AppendMenuW(menu, MF_STRING, unload_plugins, L"Unload editor plugins");
        for (std::size_t i = 0; i < commands.size(); ++i) {
            const auto title = widen(commands[i].label);
            AppendMenuW(menu, MF_STRING, first_extension + i, title.c_str());
        }
    } else {
        if (player_) {
            AppendMenuW(menu, MF_STRING, main_menu, L"Main menu");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        }
        if (multiplayer_) {
            if (multiplayer_->room().phase() == net::Phase::lobby)
                AppendMenuW(menu, MF_STRING, lobby_action, multiplayer_->is_host() ? L"Start match" : L"Ready up");
            AppendMenuW(menu, MF_STRING, network_leave, L"Leave room");
        } else {
            if (campaign_) {
                AppendMenuW(menu, MF_STRING, load_session, L"Continue from campaign checkpoint");
            } else {
                AppendMenuW(menu, MF_STRING, save_session, L"Save progress...");
                AppendMenuW(menu, MF_STRING, load_session, L"Load progress...");
                AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
                AppendMenuW(menu, MF_STRING, write_replay, L"Export replay...");
                AppendMenuW(menu, MF_STRING, inspect_replay, L"Open replay result...");
            }
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, toggle_sound, sound_.enabled() ? L"Mute game sound" : L"Enable game sound");
        AppendMenuW(menu, MF_STRING, session_diagnostics, L"Playtest diagnostics...");
    }
    RECT bounds{};
    GetWindowRect(control(button), &bounds);
    const auto choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, bounds.left,
                                       bounds.bottom, 0, hwnd_, nullptr);
    DestroyMenu(menu);
    if (choice) command(static_cast<int>(choice));
}

void Desktop::select_plugin() {
    wchar_t file[4096]{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = hwnd_;
    dialog.lpstrFilter = L"Compiled Switchyard editor plugin (*.dll)\0*.dll\0";
    dialog.lpstrTitle = L"Load a trusted editor plugin";
    dialog.lpstrFile = file;
    dialog.nMaxFile = static_cast<DWORD>(std::size(file));
    dialog.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_FILEMUSTEXIST;
    if (!GetOpenFileNameW(&dialog)) return;
    std::string error;
    status_ = plugins_.load(file, error) ? L"Editor plugin loaded. Its commands are in the Project menu." : widen(error);
}

void Desktop::show_game_menu() {
    const bool was_paused = paused_;
    paused_ = true;
    CampaignProgress saved;
    std::string ignored;
    const bool can_continue = !campaign_ || (!campaign_progress_.mission.empty() && !campaign_progress_.ended) ||
        (persist_campaign_ && load_campaign_progress(checkpoint_file(*campaign_), *campaign_, saved, ignored) && !saved.ended);
    CampaignProject cover;
    const bool reload=campaign_ && !active_campaign_mission_.empty() && active_campaign_mission_!=campaign_->entry &&
        load_campaign_project(*campaign_,campaign_root_,campaign_->entry,cover,ignored);
    switch (sy::show_menu(hwnd_, menu_for_session(), can_continue,MenuRole::entry,
            reload?&cover.project:&project_,reload?&cover.look:&look_)) {
    case MenuAction::single_player:
        if (campaign_) begin_campaign(false);
        else start(false);
        break;
    case MenuAction::host: command(network_host); break;
    case MenuAction::join: command(network_join); break;
    case MenuAction::resume:
        if (campaign_) begin_campaign(true);
        else session_file(load_session);
        break;
    case MenuAction::settings:
        status_ = L"Use Rain and Speed in the toolbar. Sound controls are under Session.";
        break;
    case MenuAction::credits:
        MessageBoxW(hwnd_, L"Built with Switchyard. Original sample art and sound.", L"Credits", MB_OK);
        break;
    case MenuAction::quit:
        PostMessageW(hwnd_, WM_CLOSE, 0, 0);
        break;
    default: paused_ = was_paused; break;
    }
}

bool Desktop::enter_campaign_mission(const CampaignProgress& next, std::string_view heading) {
    const auto* mission = campaign_mission(*campaign_, next.mission);
    if (!mission || !show_campaign_briefing(hwnd_, *campaign_, *mission, heading)) return false;
    CampaignProject assets;
    std::unique_ptr<Session> staged;
    std::string error;
    if (!open_campaign_game(*campaign_, campaign_root_, next.mission, assets, staged, error)) {
        MessageBoxW(hwnd_, widen(error).c_str(), L"Cannot start mission", MB_OK | MB_ICONERROR);
        status_ = widen(error);
        return false;
    }
    project_ = std::move(assets.project);
    authored_menu_ = std::move(assets.menu);
    sprites_ = std::move(assets.sprites);
    look_ = assets.look;
    project_path_ = std::move(assets.file);
    session_ = std::move(staged);
    campaign_progress_ = next;
    active_campaign_mission_ = next.mission;
    campaign_outcome_recorded_ = false;
    reset_camera();
    hover_.reset();
    remember_checkpoint(next);
    if(project_.scene) {
        reset_selection();paused_=true;update_controls();refresh();
        auto result=play_scene(hwnd_,project_,look_,&campaign_progress_.memory);
        if(result)finish_branch(*result);
        else status_=L"Level closed. Continue to retry.";
        return true;
    }
    if (project_.skirmish) {
        reset_selection();
        paused_ = true;
        update_controls();
        refresh();
        const auto result = play_rts(hwnd_, project_, look_, sprites_, *project_.skirmish);
        if (result) finish_branch(*result == rts::Result::victory);
        else status_ = L"Battle closed. Continue to retry this mission.";
        return true;
    }
    reset_session_ui(false);
    update_controls();
    refresh();
    return true;
}

void Desktop::remember_checkpoint(const CampaignProgress& progress) {
    if (!persist_campaign_) return;
    std::string error;
    if (!save_campaign_progress(checkpoint_file(*campaign_), *campaign_, progress, error))
        status_ = L"Campaign checkpoint could not be saved. " + widen(error);
}

void Desktop::begin_campaign(bool resume) {
    if (!campaign_) return;
    CampaignProgress next = start_campaign(*campaign_, preview_entry_);
    if (resume) {
        next = campaign_progress_;
        if (next.mission.empty()) {
            std::string error;
            if (!persist_campaign_ || !load_campaign_progress(checkpoint_file(*campaign_), *campaign_, next, error)) {
                status_ = error.empty() ? L"No campaign checkpoint." : widen(error);
                return;
            }
        }
        if (next.ended) {
            status_ = L"This campaign run has ended. Start a new campaign to play again.";
            return;
        }
    }
    enter_campaign_mission(next, resume ? "Resume campaign" : "Start campaign");
}

void Desktop::conclude_campaign_mission() {
    if (!session_ || campaign_outcome_recorded_ || snapshot()->outcome == Outcome::playing) return;
    paused_ = true;
    if (!session_->campaign_error().empty()) {
        status_ = widen(session_->campaign_error());
        MessageBoxW(hwnd_, status_.c_str(), L"Gameplay rule failed", MB_OK | MB_ICONERROR);
        update_controls();
        refresh();
        return;
    }
    if (active_campaign_mission_ != campaign_progress_.mission) return;
    finish_branch(snapshot()->outcome == Outcome::departed);
}

void Desktop::finish_branch(bool won) {
    std::string error;
    if (!finish_campaign_mission(*campaign_, campaign_progress_, won, error)) {
        status_ = widen(error);
        return;
    }
    campaign_outcome_recorded_ = true;
    remember_checkpoint(campaign_progress_);
    if (campaign_progress_.ended) {
        const auto expected = won ? L"The campaign ended in victory." : L"The campaign ended in defeat.";
        const auto summary = widen(campaign_->title) + L"\n\n" + expected;
        MessageBoxW(hwnd_, summary.c_str(), L"Campaign debrief", MB_OK | MB_ICONINFORMATION);
        if(project_.scene||project_.skirmish) PostMessageW(hwnd_,WM_APP+1,0,0);
    } else {
        PostMessageW(hwnd_, WM_APP + 3, won, 0);
    }
    update_controls();
    refresh();
}

MenuDocument Desktop::menu_for_session() const {
    const auto* state = snapshot();
    const auto elapsed = state ? state->tick / ticks_per_second : 0;
    const auto seconds = std::to_string(elapsed % 60);
    const auto elapsed_label = std::to_string(elapsed / 60) + ":" + (seconds.size() == 1 ? "0" : "") + seconds;
    const char* outcome = "Ready";
    if (state) {
        const bool authored = world().mission || (session_ && session_->has_campaign_rules()) ||
                              world().objective != ObjectiveMode::evacuation;
        switch (state->outcome) {
        case Outcome::playing: outcome = "Mission in progress"; break;
        case Outcome::departed: outcome = authored ? "Mission complete" : "Train departed safely"; break;
        case Outcome::not_charged: outcome = authored ? "Mission unresolved" : "Departure missed"; break;
        case Outcome::destroyed: outcome = authored ? "Mission failed" : "Train destroyed"; break;
        }
        if (session_ && !session_->campaign_error().empty()) outcome = "Gameplay rule error";
    }
    return bind_menu(authored_menu_, {campaign_ ? campaign_->title : project_.title, outcome, elapsed_label});
}

void Desktop::show_match_menu(MenuRole role) {
    if (!session_) return;
    if (menu_screen_for(authored_menu_, role) < 0) {
        if (role == MenuRole::pause) command(pause);
        return;
    }
    paused_ = true;
    const auto action = sy::show_menu(hwnd_, menu_for_session(), true, role);
    if (action == MenuAction::single_player) {
        start(false);
    } else if (action == MenuAction::return_main) {
        show_game_menu();
    } else if (action == MenuAction::quit) {
        PostMessageW(hwnd_, WM_CLOSE, 0, 0);
    } else if (role == MenuRole::pause) {
        paused_ = false;
        previous_ = Clock::now();
    }
    update_controls();
    refresh();
}

void Desktop::session_file(int id) {
    if (campaign_) {
        if (id == load_session) begin_campaign(true);
        return;
    }
    if (!session_) return;
    const bool replay = id == write_replay || id == inspect_replay;
    const bool saving = id == write_replay || id == save_session;
    const bool was_paused = paused_;
    paused_ = true;
    wchar_t path[4096]{};
    if (saving) wcscpy_s(path, replay ? L"Session.syreplay" : L"Session.sysave");
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = hwnd_;
    dialog.lpstrFilter = replay ? L"Switchyard replay\0*.syreplay\0" : L"Switchyard progress\0*.sysave\0";
    dialog.lpstrFile = path;
    dialog.nMaxFile = static_cast<DWORD>(std::size(path));
    dialog.lpstrDefExt = replay ? L"syreplay" : L"sysave";
    dialog.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | (saving ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    if (!(saving ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog))) {
        paused_ = was_paused;
        return;
    }
    std::string error;
    const bool success = replay ? (saving ? session_->write_replay(path, error) : session_->replay(path, error))
                                : (saving ? session_->save(path, error) : session_->load(path, error));
    if (success && !saving) {
        accumulated_ = {};
        selected_ = 0;
        activity_.clear();
    }
    paused_ = success && !saving ? true : was_paused;
    previous_ = Clock::now();
    status_ = success ? (saving ? L"Session data saved." : L"Session loaded and paused.") : widen(error);
}

bool Desktop::apply_visual_mission(std::optional<MissionDocument> document, std::string& error) {
    auto draft = project_;
    draft.mission = std::move(document);
    if ((draft.mission && !stabilize_actor_ids(draft, error)) || !validate(draft, error)) return false;
    if (draft != project_) {
        remember();
        project_ = std::move(draft);
    }
    return true;
}

bool Desktop::export_authored_campaign(HWND owner, const Campaign& campaign, const fs::path& source, std::string& error) {
    wchar_t path[4096]{};
    wcsncpy_s(path, L"Campaign release", _TRUNCATE);
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrTitle = L"Publish to a new folder";
    dialog.lpstrFilter = L"Release folder\0*.*\0";
    dialog.lpstrFile = path;
    dialog.nMaxFile = static_cast<DWORD>(std::size(path));
    dialog.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_NOTESTFILECREATE;
    if (!GetSaveFileNameW(&dialog)) { error.clear(); return false; }
    const auto root = source.empty() ? fs::current_path() : fs::absolute(source).parent_path();
    if (!export_campaign(campaign, root, binary_directory() / L"Game.exe", fs::path(path), error)) return false;
    MessageBoxW(owner, L"The staged Windows game is ready. Open Game.exe in the new release folder.",
                L"Campaign exported", MB_OK | MB_ICONINFORMATION);
    return true;
}

bool Desktop::preview_authored_campaign(HWND owner, const Campaign& campaign, const fs::path& source,
                                       const std::string& entry, std::string& error) {
    const auto root = source.empty() ? fs::current_path() : fs::absolute(source).parent_path();
    if (!validate_campaign(campaign, error)) return false;
    if (!campaign.plugins.empty() &&
        MessageBoxW(owner, L"This draft lists native gameplay DLLs. Playtest only if you trust those files.",
                    L"Playtest with native plugins", MB_OKCANCEL | MB_ICONINFORMATION) != IDOK) {
        error.clear();
        return false;
    }
    CampaignProject assets;
    if (!load_campaign_project(campaign, root, entry.empty()?campaign.entry:entry, assets, error)) return false;
    Desktop preview(std::move(assets.project), true, std::move(assets.file), std::move(assets.menu),
                    std::move(assets.sprites), assets.look, entry.empty()?0:1, campaign, root, false, entry);
    if (preview.show(GetModuleHandleW(nullptr), SW_SHOW) == 0) return true;
    error = "The campaign preview could not open.";
    return false;
}

void Desktop::games(){
    if(player_||playing())return;
    if(!allow_project_replacement())return;
    auto path=browse_game(hwnd_,draft_campaign_,draft_campaign_path_,project_path_,export_authored_campaign,preview_authored_campaign);
    if(!path.empty() && file_dialog(false,path)){
        status_=widen(draft_campaign_.title)+L"    /    "+widen(project_.title)+L"    /    F2 returns to the game workspace.";
        reset_camera();
    }
}

void Desktop::command(int id) {
    if (id >= first_extension) {
        const auto choices = plugins_.commands();
        const auto index = static_cast<std::size_t>(id - first_extension);
        if (index >= choices.size()) return;
        std::string error;
        auto draft = project_;
        if (plugins_.invoke(choices[index].id, draft, error)) {
            if (project_ != draft) {
                remember();
                project_ = std::move(draft);
                update_controls();
            }
            status_ = widen(plugins_.latest_message());
        } else {
            status_ = widen(error);
        }
        refresh();
        return;
    }
    switch (id) {
    case open_file: if (!playing()) file_dialog(false); break;
    case save_file: if (!playing()) file_dialog(true,draft_campaign_path_.empty()?fs::path{}:project_path_); break;
    case game_workspace: games();break;
    case surface_browser:
        if(!playing()&&!player_){
            const int surface=select_surface(hwnd_,surface_);
            if(surface>=0){
                surface_=surface;
                constexpr Brush brushes[]{dirt,road,rail,water,concrete,grass};
                choose_brush(surface?brushes[int(land::surface_tile(surface))]:dirt);
                status_=surface?widen(land::surface_name(surface))+L"    /    Drag to paint this surface.":L"Automatic terrain restored.";
            }
        } break;
    case undo:
        if (!playing() && !undo_.empty()) {
            const auto high_water = project_.id_high_water;
            const bool resized = undo_.back().width != project_.width || undo_.back().height != project_.height;
            redo_.push_back(project_);
            project_ = std::move(undo_.back());
            undo_.pop_back();
            if (high_water > project_.id_high_water) {
                std::string error;
                if (stabilize_actor_ids(project_, error)) project_.id_high_water = std::max(high_water, project_.id_high_water);
            }
            selected_ = 0;
            if (resized) { selected_region_.reset(); hover_.reset(); reset_camera(); }
            status_ = L"Edit undone.";
        }
        break;
    case redo:
        if (!playing() && !redo_.empty()) {
            const auto high_water = project_.id_high_water;
            const bool resized = redo_.back().width != project_.width || redo_.back().height != project_.height;
            undo_.push_back(project_);
            project_ = std::move(redo_.back());
            redo_.pop_back();
            if (high_water > project_.id_high_water) {
                std::string error;
                if (stabilize_actor_ids(project_, error)) project_.id_high_water = std::max(high_water, project_.id_high_water);
            }
            selected_ = 0;
            if (resized) { selected_region_.reset(); hover_.reset(); reset_camera(); }
            status_ = L"Edit restored.";
        }
        break;
    case play:
        if (!player_) {
            if (playing()) { session_.reset(); multiplayer_.reset(); reset_selection(); status_.clear(); }
            else if(project_.scene) run_scene();
            else if (project_.skirmish) run_skirmish();
            else start(false);
        }
        break;
    case pause:
        if (session_) { paused_ = !paused_; previous_ = Clock::now(); }
        break;
    case step: if (session_ && paused_) { session_->step(); play_events(); } break;
    case restart: if (session_) start(player_ || paused_); break;
    case export_build: if (!playing()) publish(); break;
    case export_archive: if (!playing()) publish(ExportKind::archive); break;
    case export_coop_kit: if (!playing()) publish(ExportKind::coop); break;
    case fit_world:
        hover_.reset();
        view_.fit_map(viewport_, world(), camera_);
        break;
    case copy_region:
        if (!player_ && !playing() && active_brush() == select_terrain && selected_region_) {
            const auto [a, b] = *selected_region_;
            if (auto stamp = copy_terrain_region(project_, a, b)) {
                terrain_clipboard_ = std::move(stamp);
                choose_brush(stamp_terrain);
                selected_region_.reset();
                hover_.reset();
                status_ = L"Copied " + std::to_wstring(terrain_clipboard_->width) + L" × " +
                          std::to_wstring(terrain_clipboard_->height) + L" terrain. Click to place the stamp.";
                SetFocus(hwnd_);
            }
        }
        break;
    case paste_region:
        if (!player_ && !playing() && terrain_clipboard_) {
            choose_brush(stamp_terrain);
            selected_ = 0;
            selected_region_.reset();
            status_.clear();
            SetFocus(hwnd_);
        }
        break;
    case rotate_region:
    case mirror_region:
        if (!player_ && !playing() && active_brush() == stamp_terrain && terrain_clipboard_) {
            if (id == rotate_region) rotate_terrain_stamp(*terrain_clipboard_);
            else mirror_terrain_stamp(*terrain_clipboard_);
            status_ = L"Stamp is " + std::to_wstring(terrain_clipboard_->width) + L" × " +
                      std::to_wstring(terrain_clipboard_->height) + L" cells. Click to place it.";
            SetFocus(hwnd_);
        }
        break;
    case project_menu: if (!playing()) show_menu(project_menu); break;
    case session_menu:
        if (playing()) show_menu(session_menu);
        else if (campaign_) show_game_menu();
        break;
    case mission_briefing: show_mission_briefing(); break;
    case skirmish_designer:
        if (!player_ && !playing()) {
            if(project_.scene){
                auto draft=project_;
                if(edit_scene(hwnd_,draft,look_)&&draft!=project_){remember();project_=std::move(draft);status_=L"Level updated. F5 to play.";}
                break;
            }
            auto draft = project_.skirmish;
            if (edit_rts(hwnd_, project_, look_, sprites_, draft) && draft != project_.skirmish) {
                remember();
                project_.skirmish = std::move(draft);
                selected_ = 0;
                status_ = project_.skirmish ? L"Skirmish applied. Press F5 to command your base." :
                                               L"Tactical play restored.";
            }
        }
        break;
    case mission_designer:
        if (!player_ && !playing()) {
            auto draft = project_.mission;
            if (edit_visual_mission(hwnd_, project_, draft, &look_, &sprites_)) {
                std::string error;
                if (apply_visual_mission(std::move(draft), error))
                    status_ = project_.mission ? L"Mission applied. Press F5 to playtest its objectives and triggers." : L"Using the built-in win condition.";
                else status_ = widen(error);
            }
        }
        break;
    case campaign_workshop:
        if (!playing()) {
            if (draft_campaign_.id.empty()) draft_campaign_ = {"campaign", project_.title, {}, {}, {}, {}};
            if (edit_campaign(hwnd_, draft_campaign_, draft_campaign_path_, project_path_,
                              export_authored_campaign, preview_authored_campaign)) {
                status_ = L"Campaign designer closed.";
            }
        }
        break;
    case load_plugin: if (!player_ && !playing()) select_plugin(); break;
    case unload_plugins: plugins_.clear(); status_ = L"Editor plugins unloaded."; break;
    case main_menu: if (player_) show_game_menu(); break;
    case network_host: start_network(true); break;
    case network_join: start_network(false); break;
    case lobby_action:
        if (multiplayer_) {
            const bool host = multiplayer_->is_host();
            const bool accepted = host ? multiplayer_->start() : multiplayer_->ready();
            status_ = accepted ? (host ? L"Match started." : L"Ready. The host can start the match.") : widen(multiplayer_->error());
        }
        break;
    case network_leave:
        multiplayer_.reset();
        if (player_) start(true);
        reset_selection();
        status_ = L"Left the room.";
        break;
    case menu_workshop:
        if (!playing()) {
            const auto path = project_path_.empty() ? fs::path{} : menu_sidecar(project_path_);
            if (edit_menu(hwnd_, authored_menu_, path,&project_,&look_)) {
                if (!path.empty()) saved_menu_ = authored_menu_;
                status_ = path.empty() ? L"Game menu updated. Save the project to keep it." : L"Game menu saved.";
            }
        }
        break;
    case rule_workshop:
        if (!playing()) show_rule_workbench(hwnd_);
        break;
    case strategy_lab:
        if (!playing()) strategy::show_strategy_lab(hwnd_);
        break;
    case sprite_workshop:
        if (!playing()) {
            const auto path = project_path_.empty() ? fs::path{} : sprite_sidecar(project_path_);
            if (edit_sprites(hwnd_, sprites_, path)) {
                sprites_dirty_ = path.empty();
                status_ = path.empty() ? L"Sprites updated. Save the project to keep them." : L"Sprites saved.";
            }
        }
        break;
    case look_workshop:
        if (!playing()) {
            const auto path = project_path_.empty() ? fs::path{} : look_sidecar(project_path_);
            if (edit_scene_look(hwnd_, look_, path, &project_, &sprites_)) {
                if (!path.empty()) saved_look_ = look_;
                status_ = path.empty() ? L"Scene look updated. Save the project to keep it." : L"Scene look saved.";
            }
        }
        break;
    case new_brinehook:
    case new_signal_hill:
    case new_mesa:
    case new_pass:
    case new_valley:
    case new_relay:
    case new_escort:
    case new_frontier:
    case new_blank:
        if (!playing()) {
            const auto key = id == new_mesa ? Starter::copper_mesa : id == new_pass ? Starter::white_pass :
                id == new_valley ? Starter::juniper_valley : id == new_relay ? Starter::relay_crossing :
                id == new_escort ? Starter::canyon_escort :
                id == new_frontier ? Starter::frontier :
                id == new_brinehook ? Starter::brinehook : id == new_signal_hill ? Starter::signal_hill : Starter::blank;
            auto source = make_starter(key);
            if (key == Starter::blank && !edit_map_size(hwnd_, source.project, true)) break;
            if (!allow_project_replacement()) break;
            auto original = source.project;
            if (key == Starter::relay_crossing || key == Starter::canyon_escort) {
                auto doc = source.project.mission;
                if (!edit_visual_mission(hwnd_, source.project, doc, &source.look)) break;
                source.project.mission = std::move(doc);
                std::string error;
                if (!validate(source.project, error)) { status_ = widen(error); break; }
            }
            project_ = std::move(source.project);
            saved_project_ = std::move(original);
            undo_.clear();
            redo_.clear();
            project_path_.clear();
            load_authored_menu();
            saved_menu_ = authored_menu_;
            load_authored_sprites();
            sprites_dirty_ = false;
            look_ = source.look;
            saved_look_ = look_;
            selected_ = 0;
            selected_region_.reset();
            hover_.reset();
            reset_camera();
            status_ = widen(project_.title) + L" ready to edit.";
        }
        break;
    case mission_settings:
    case unit_workshop:
    case resize_world:
        if (!playing()) {
            auto draft = project_;
            const bool edited = id == resize_world ? edit_map_size(hwnd_, draft, false) :
                id == mission_settings ? edit_mission(hwnd_, draft) : edit_units(hwnd_, draft);
            if (edited && draft != project_) {
                const bool resized = draft.width != project_.width || draft.height != project_.height;
                if (project_.title != draft.title && authored_menu_ == default_menu(project_.title)) {
                    authored_menu_ = default_menu(draft.title);
                }
                remember();
                project_ = std::move(draft);
                if (resized) {
                    selected_region_.reset();
                    hover_.reset();
                    reset_camera();
                    status_ = L"Map resized to " + std::to_wstring(project_.width) + L" × " + std::to_wstring(project_.height);
                } else {
                    status_ = id == mission_settings ? L"Mission settings updated." : L"Unit template updated.";
                }
            }
        }
        break;
    case toggle_sound: sound_.set_enabled(!sound_.enabled()); break;
    case session_diagnostics: show_diagnostics(); break;
    case save_session:
    case load_session:
    case write_replay:
    case inspect_replay: session_file(id); break;
    case apply_delay:
        if (!playing()) {
            wchar_t input[12]{};
            GetWindowTextW(control(delay), input, static_cast<int>(std::size(input)));
            wchar_t* tail{};
            const long seconds = std::wcstol(input, &tail, 10);
            if (tail == input || *tail || seconds < 1 || seconds > 999) {
                status_ = L"Enter a flood delay from 1 to 999 seconds.";
                break;
            }
            if (seconds * ticks_per_second != project_.flood_ticks) {
                remember();
                project_.flood_ticks = static_cast<int>(seconds) * ticks_per_second;
                status_ = L"Flood delay updated.";
            }
        }
        break;
    case pair_gp:
    case pair_gs:
    case pair_ps:
        if (playing()) {
            constexpr std::uint8_t choices[] = {charge_and_pump, charge_and_sentry, pump_and_sentry};
            if (send_order(OrderType::feeds, 0, choices[id - pair_gp])) status_ = L"Power order accepted.";
        }
        break;
    case rain_toggle: rain_ = !rain_; break;
    case speed_toggle: speed_ = speed_ == 1 ? 2 : speed_ == 2 ? 4 : speed_ == 4 ? 8 : 1; break;
    default: return;
    }
    update_controls();
    refresh();
}

LRESULT Desktop::handle(UINT msg, WPARAM wparam, LPARAM lparam) {
    const POINT point{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
    switch (msg) {
    case WM_CREATE: make_controls(); SetTimer(hwnd_, 1, 16, nullptr); return 0;
    case WM_DESTROY: KillTimer(hwnd_, 1); PostQuitMessage(0); return 0;
    case WM_CLOSE:
        if (allow_project_replacement()) DestroyWindow(hwnd_);
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: layout(); refresh(); return 0;
    case WM_GETMINMAXINFO: {
        auto* limits = reinterpret_cast<MINMAXINFO*>(lparam);
        limits->ptMinTrackSize = {1040, 820};
        return 0;
    }
    case WM_TIMER: advance(); return 0;
    case WM_PAINT: {
        PAINTSTRUCT context{};
        paint(BeginPaint(hwnd_, &context));
        EndPaint(hwnd_, &context);
        return 0;
    }
    case WM_COMMAND:
        if (HIWORD(wparam) == BN_CLICKED) command(LOWORD(wparam));
        else if (HIWORD(wparam) == CBN_SELCHANGE && (LOWORD(wparam) == tool || LOWORD(wparam) == stroke_mode)) {
            if (LOWORD(wparam) == tool) {
                const auto brush = active_brush();
                surface_=0;
                if (brush != select_terrain) selected_region_.reset();
                if (brush == select_terrain || brush == stamp_terrain) selected_ = 0;
            }
            status_.clear();
            update_controls();
            refresh();
        }
        return 0;
    case WM_APP + 1:
        if (wparam == 1 && campaign_) begin_campaign(false);
        else if (wparam == 1) start(false);
        else if (wparam == 2) start_network(true);
        else if (wparam == 3) start_network(false);
        else show_game_menu();
        update_controls();
        refresh();
        return 0;
    case WM_APP + 2:
        if (campaign_) conclude_campaign_mission();
        else show_match_menu(MenuRole::debrief);
        return 0;
    case WM_APP + 3:
        if (campaign_ && !campaign_progress_.ended)
            enter_campaign_mission(campaign_progress_, wparam ? "Victory — next mission" : "Defeat — alternate mission");
        return 0;
    case WM_DRAWITEM:
        draw_button(*reinterpret_cast<const DRAWITEMSTRUCT*>(lparam));
        return TRUE;
    case WM_KEYDOWN:
        if (painting_ || selection_start_) {
            if (wparam == VK_ESCAPE) ReleaseCapture();
            return 0;
        }
        if (wparam == VK_HOME) command(fit_world);
        else if (wparam == VK_F5) command(play);
        else if (wparam == VK_SPACE) command(pause);
        else if (wparam == VK_ESCAPE && player_ && session_) show_match_menu(MenuRole::pause);
        else if (wparam == VK_OEM_PERIOD) command(step);
        else if (wparam == 'S' && GetKeyState(VK_CONTROL) < 0) command(save_file);
        else if (wparam == 'Z' && GetKeyState(VK_CONTROL) < 0) command(undo);
        else if (wparam == 'Y' && GetKeyState(VK_CONTROL) < 0) command(redo);
        else if (wparam == 'C' && GetKeyState(VK_CONTROL) < 0) command(copy_region);
        else if (wparam == 'V' && GetKeyState(VK_CONTROL) < 0) command(paste_region);
        else if (wparam == 'S' && playing()) stop_selection();
        else if (wparam == 'R' && active_brush() == stamp_terrain) command(rotate_region);
        else if (wparam == 'M' && active_brush() == stamp_terrain) command(mirror_region);
        else if (wparam == VK_ESCAPE && !playing() && (active_brush() == select_terrain || active_brush() == stamp_terrain)) {
            choose_brush(select_actor);
            selected_region_.reset();
            status_.clear();
            update_controls();
            refresh();
        }
        else if (wparam >= '1' && wparam <= '9' && playing()) {
            auto& group = control_groups_[wparam - '1'];
            if (GetKeyState(VK_CONTROL) < 0) {
                std::erase_if(selected_units_, [&](auto id) { return !commandable(id); });
                group = selected_units_;
                status_ = group.empty() ? L"Control group cleared." : L"Control group " + std::to_wstring(wparam - '0') + L" saved.";
                refresh();
            } else if (!group.empty()) {
                set_play_selection(group, false);
                status_ = L"Control group " + std::to_wstring(wparam - '0') + L" selected.";
                refresh();
            } else if (wparam <= '3' && world().objective == ObjectiveMode::evacuation) {
                command(pair_gp + static_cast<int>(wparam - '1'));
            }
        }
        else if (wparam == VK_DELETE && selected_ && !playing()) {
            const auto target = std::find_if(project_.placements.begin(), project_.placements.end(),
                                            [&](const Placement& item) { return item.id == selected_; });
            if (target != project_.placements.end() &&
                (target->kind != Actor::train || project_.objective != ObjectiveMode::evacuation)) {
                auto draft = project_;
                std::string error;
                if (stabilize_actor_ids(draft, error)) {
                    draft.placements.erase(draft.placements.begin() + (target - project_.placements.begin()));
                    if (validate_mission_document(draft, error)) {
                        remember();
                        project_ = std::move(draft);
                        selected_ = 0;
                    }
                }
                if (!error.empty()) status_ = widen(error);
                update_controls();
                refresh();
            }
        }
        return 0;
    case WM_LBUTTONDOWN:
        if (!PtInRect(&viewport_, point)) return 0;
        SetFocus(hwnd_);
        if (view_.center_from_map(viewport_, world(), camera_, point)) {
            hover_.reset();
            refresh();
            return 0;
        }
        if (playing()) {
            selection_start_ = selection_end_ = point;
            additive_selection_ = (wparam & MK_SHIFT) != 0;
            SetCapture(hwnd_);
        } else {
            painting_ = true;
            dirty_stroke_ = false;
            last_cell_.reset();
            stroke_start_.reset();
            painted_.assign(project_.terrain.size(), false);
            water_exclusions_.clear();
            status_.clear();
            SetCapture(hwnd_);
            edit(point);
        }
        refresh();
        return 0;
    case WM_LBUTTONUP:
        if (selection_start_) {
            finish_selection(point);
            ReleaseCapture();
            refresh();
            return 0;
        }
        if (painting_) {
            if (PtInRect(&viewport_, point)) {
                if (active_brush() == stamp_terrain) {
                    if (const auto cell = view_.pick(viewport_, project_, camera_, point)) use_terrain_stamp(*cell);
                } else {
                    edit(point);
                }
            }
            finish_stroke();
            painting_ = false;
            ReleaseCapture();
            update_controls();
            refresh();
        }
        return 0;
    case WM_RBUTTONUP:
        if (PtInRect(&viewport_, point)) walk_order(point);
        return 0;
    case WM_MBUTTONDOWN:
        if (PtInRect(&viewport_, point) && !painting_ && !selection_start_) {
            panning_ = true;
            pan_start_ = point;
            SetCapture(hwnd_);
        }
        return 0;
    case WM_MBUTTONUP:
        if (panning_) { panning_ = false; ReleaseCapture(); }
        return 0;
    case WM_CAPTURECHANGED:
        panning_ = painting_ = false;
        stroke_start_.reset();
        selection_start_.reset();
        update_controls();
        refresh();
        return 0;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
        TrackMouseEvent(&track);
        if (panning_) {
            camera_.pan_x += point.x - pan_start_.x;
            camera_.pan_y += point.y - pan_start_.y;
            pan_start_ = point;
        }
        if (painting_ && PtInRect(&viewport_, point)) edit(point);
        if (selection_start_) selection_end_ = point;
        hover_ = PtInRect(&viewport_, point) ? view_.pick(viewport_, world(), camera_, point) : std::nullopt;
        refresh();
        return 0;
    }
    case WM_MOUSELEAVE: hover_.reset(); refresh(); return 0;
    case WM_MOUSEWHEEL: {
        POINT local = point;
        ScreenToClient(hwnd_, &local);
        if (!painting_ && !selection_start_ && PtInRect(&viewport_, local)) {
            view_.zoom_at(viewport_, world(), camera_, local, GET_WHEEL_DELTA_WPARAM(wparam) / WHEEL_DELTA);
            refresh();
        }
        return 0;
    }
    default: return DefWindowProcW(hwnd_, msg, wparam, lparam);
    }
}

} // namespace

int run_desktop(HINSTANCE instance, int show, bool player) {
    SetProcessDPIAware();
    Project project = make_starter(Starter::blank).project;
    int argc{};
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool check = false;
    int startup = 0;
    fs::path campaign_smoke_report;
    fs::path mission_orders, mission_report,game_orders,game_report;
    bool campaign_smoke_loss = false;
    fs::path file = player ? binary_directory() / L"game.syd" : fs::path{};
    for (int index = 1; index < argc; ++index) {
        const std::wstring_view argument(argv[index]);
        if (argument == L"--check") check = true;
        else if ((argument == L"--campaign-smoke" || argument == L"--campaign-smoke-loss") && index + 1 < argc) {
            campaign_smoke_loss = argument == L"--campaign-smoke-loss";
            campaign_smoke_report = fs::path(argv[++index]);
        }
        else if (argument == L"--mission-test" && index + 2 < argc) {
            mission_orders = argv[++index];
            mission_report = argv[++index];
        }
        else if (argument == L"--game-test" && index+2<argc){game_orders=argv[++index];game_report=argv[++index];}
        else if (argument == L"--solo") startup = 1;
        else if (argument == L"--host-local") startup = 2;
        else if (argument == L"--join-local") startup = 3;
        else if (!player && !argument.starts_with(L"--")) file = fs::path(argument);
    }
    if (argv) LocalFree(argv);
    std::error_code ec;
    const auto campaign_file = player ? binary_directory() / L"campaign.sycampaign":file;
    if(!player && file.extension()==L".sycampaign"){
        Campaign game;
        std::string why;
        if(!load_campaign(file,game,why)||!validate_campaign_files(game,file.parent_path(),why))return 7;
        if(check)return 0;
        if(!game_orders.empty()){
            std::ifstream stream(game_orders);std::ofstream report(game_report,std::ios::binary);
            if(!stream||!report||!book::play_book(game,file.parent_path(),stream,report,why)){report<<why;return 9;}
            return 0;
        }
        CampaignProject first;
        if(!load_campaign_project(game,file.parent_path(),game.entry,first,why))return 7;
        Desktop studio(std::move(first.project),false,first.file,std::move(first.menu),std::move(first.sprites),first.look,0);
        studio.set_book(std::move(game),file);
        return studio.show(instance,show);
    }
    if (player && fs::is_regular_file(campaign_file, ec)) {
        if (!mission_orders.empty()) return 9;
        Campaign campaign;
        std::string error;
        if (!load_campaign(campaign_file, campaign, error, true)) {
            if (!check && campaign_smoke_report.empty())
                MessageBoxW(nullptr, widen(error).c_str(), L"Cannot open campaign", MB_OK | MB_ICONERROR);
            return 7;
        }
        const auto root = campaign_file.parent_path();
        if(!game_orders.empty()){
            std::ifstream stream(game_orders);std::ofstream report(game_report,std::ios::binary);
            if(!stream||!report||!book::play_book(campaign,root,stream,report,error)){report<<error;return 9;}
            return 0;
        }
        if (!campaign_smoke_report.empty()) {
            std::ofstream report(campaign_smoke_report, std::ios::binary);
            const bool ok = report && play_campaign_reference(campaign, root, report, error, campaign_smoke_loss);
            if (!ok && report) report << "error=" << error << '\n';
            return ok ? 0 : 8;
        }
        if (check) return 0;
        CampaignProject assets;
        if (!load_campaign_project(campaign, root, campaign.entry, assets, error)) {
            MessageBoxW(nullptr, widen(error).c_str(), L"Cannot open first mission", MB_OK | MB_ICONERROR);
            return 7;
        }
        return Desktop(std::move(assets.project), true, std::move(assets.file), std::move(assets.menu),
                       std::move(assets.sprites), assets.look, startup, std::move(campaign), root).show(instance, show);
    }
    if (!campaign_smoke_report.empty()) return 7;
    auto strategy_file = file;
    if (player && !fs::is_regular_file(file, ec)) strategy_file = binary_directory() / L"game.systrategy";
    if (strategy_file.extension() == L".systrategy" && (!player || fs::is_regular_file(strategy_file, ec))) {
        strategy::Definition data;
        std::string error;
        if (!strategy::load_strategy_file(strategy_file, data, error)) {
            if (!check) MessageBoxW(nullptr, widen(error).c_str(), L"Cannot open strategy project", MB_OK | MB_ICONERROR);
            return 5;
        }
        return check ? 0 : strategy::run_strategy_window(data);
    }
    if (player || !file.empty()) {
        std::string error;
        if (!load_project(file, project, error)) {
            if (!check) {
                const auto explanation = widen(error) + L"\n\n" + file.wstring();
                MessageBoxW(nullptr, explanation.c_str(), L"Cannot open project", MB_OK | MB_ICONERROR);
            }
            return 2;
        }
    }
    auto menu = default_menu(project.title);
    SpriteBank sprites;
    SceneLook look = default_project_look(project);
    const auto menu_file = menu_sidecar(file);
    if (!file.empty() && fs::is_regular_file(menu_file, ec)) {
        std::string error;
        if (!load_menu(menu_file, menu, error)) {
            if (check) return 3;
            MessageBoxW(nullptr, widen(error).c_str(), L"Cannot open game menu", MB_OK | MB_ICONERROR);
            return 3;
        }
    }
    const auto sprite_file = sprite_sidecar(file);
    if (!file.empty() && fs::is_regular_file(sprite_file, ec)) {
        std::string error;
        if (!load_sprites(sprite_file, sprites, error)) {
            if (check) return 4;
            MessageBoxW(nullptr, widen(error).c_str(), L"Cannot open sprites", MB_OK | MB_ICONERROR);
            return 4;
        }
    }
    const auto look_file = look_sidecar(file);
    if (!file.empty() && fs::is_regular_file(look_file, ec)) {
        std::string error;
        if (!load_look(look_file, look, error)) {
            if (check) return 6;
            MessageBoxW(nullptr, widen(error).c_str(), L"Cannot open scene look", MB_OK | MB_ICONERROR);
            return 6;
        }
    }
    if ((project.skirmish||project.scene) && !can_start_game(menu)) return 3;
    if (check) return 0;
    if(player && project.scene && mission_orders.empty()){
        if(menu==default_menu(project.title)||startup==1) play_scene(nullptr,project,look);
        else for(;;){
            auto action=show_menu(nullptr,bind_menu(menu,{project.title,{},{}}),false,MenuRole::entry,&project,&look);
            if(action==MenuAction::quit||action==MenuAction::none)break;
            if(action==MenuAction::single_player)play_scene(nullptr,project,look);
        }
        return 0;
    }
    if (player && project.skirmish && mission_orders.empty()) {
        if (startup == 2 || startup == 3){
            play_rts(nullptr,project,look,sprites,*project.skirmish,startup-1);
            return 0;
        }
        const bool custom = menu != default_menu(project.title);
        if (!custom || startup == 1) {
            play_rts(nullptr, project, look, sprites, *project.skirmish);
            return 0;
        }
        const auto home = bind_menu(menu, {project.title, {}, {}});
        for (;;) {
            const auto action = show_menu(nullptr, home, false, MenuRole::entry,&project,&look);
            if (action == MenuAction::none || action == MenuAction::quit) return 0;
            if (action == MenuAction::single_player) play_rts(nullptr, project, look, sprites, *project.skirmish);
            else if(action==MenuAction::host||action==MenuAction::join){
                if(auto addr=ask_address(nullptr))play_rts(nullptr,project,look,sprites,*project.skirmish,action==MenuAction::host?1:2,*addr);
            }
            else MessageBoxW(nullptr, L"Choose Single player to play the skirmish.", L"Skirmish", MB_OK);
        }
    }
    Desktop desktop(std::move(project), player, file, std::move(menu), std::move(sprites), look, startup);
    if (!mission_orders.empty()) return desktop.prove_mission(mission_orders, mission_report);
    return desktop.show(instance, show);
}

} // namespace sy
