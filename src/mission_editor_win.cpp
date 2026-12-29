#include "mission_editor_win.hpp"
#include "content.hpp"
#include "map_edit.hpp"
#include "route_diagnostics.hpp"
#include "sample.hpp"
#include "view_win.hpp"

#include <windowsx.h>
#include <algorithm>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>

namespace sy {
namespace {
using U32 = std::uint32_t;
using Text = std::wstring;
constexpr COLORREF charcoal = RGB(16, 24, 31), section = RGB(26, 38, 48),
    surface = RGB(34, 49, 61), field = RGB(13, 22, 29), line = RGB(60, 79, 91),
    ink = RGB(232, 239, 237), muted = RGB(168, 187, 196), green = RGB(118, 226, 195),
    active = RGB(31, 81, 80), gold = RGB(255, 195, 105), dim = RGB(108, 127, 136);

Text wide(std::string_view bytes) {
    int n = MultiByteToWideChar(CP_UTF8, 0, bytes.data(), int(bytes.size()), nullptr, 0);
    Text result(n, 0);
    if (n) MultiByteToWideChar(CP_UTF8, 0, bytes.data(), int(bytes.size()), result.data(), n);
    return result;
}
std::string utf8(std::wstring_view s) {
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), int(s.size()), nullptr, 0, nullptr, nullptr);
    std::string result(n, 0);
    if (n) WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), int(s.size()), result.data(), n, nullptr, nullptr);
    return result;
}
Text text(HWND widget) {
    Text title(GetWindowTextLengthW(widget) + 1, 0);
    title.resize(GetWindowTextW(widget, title.data(), int(title.size())));
    return title;
}
Text coords(Cell c) { return L"(" + std::to_wstring(c.x) + L", " + std::to_wstring(c.y) + L")"; }
Text seconds(int ticks) {
    const auto t = std::to_wstring(100 + ticks % ticks_per_second * 100 / ticks_per_second).substr(1);
    return std::to_wstring(ticks / ticks_per_second) + (t == L"00" ? L"" : L"." + t);
}
std::optional<int> parse_time(std::wstring_view s) {
    // Native edit fields display seconds. Preserve the simulation's exact
    // 50 ms ticks, including fractional values, across a full edit cycle.
    if (s.empty() || s.size() > 10) return {};
    int whole = 0, fraction = 0, decimals = -1;
    for (wchar_t c : s) {
        if ((c == L'.' || c == L',') && decimals < 0) { decimals = 0; continue; }
        if (c < L'0' || c > L'9') return {};
        if (decimals < 0) {
            if (whole > 1000000) return {};
            whole = whole * 10 + (c - L'0');
        } else {
            if (++decimals > 2) return {};
            fraction = fraction * 10 + (c - L'0');
        }
    }
    if (decimals == 0) return {};
    if (decimals == 1) fraction *= 10;
    if (fraction * ticks_per_second % 100) return {};
    return whole * ticks_per_second + fraction * ticks_per_second / 100;
}

void box(HDC dc, RECT r, COLORREF c, bool frame = false) {
    SetDCBrushColor(dc, c);
    auto brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    if (frame) FrameRect(dc, &r, brush); else FillRect(dc, &r, brush);
}
void label(HDC dc, RECT r, const Text& value, HFONT font, COLORREF c, UINT align = DT_LEFT) {
    auto previous = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, c);
    DrawTextW(dc, value.c_str(), int(value.size()), &r, DT_NOPREFIX | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | align);
    SelectObject(dc, previous);
}
int span(const RECT& r) { return int(r.right - r.left); }
int height(const RECT& r) { return int(r.bottom - r.top); }
struct Fonts {
    static HFONT font(int px, int weight) {
        return CreateFontW(-px, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    }
    HFONT heading{font(21, FW_SEMIBOLD)}, normal{font(15, FW_NORMAL)},
          small{font(13, FW_NORMAL)}, medium{font(14, FW_SEMIBOLD)};
    HBRUSH field_brush{CreateSolidBrush(field)}, section_brush{CreateSolidBrush(section)};
    ~Fonts() {
        for (auto f : {heading, normal, small, medium}) if (f) DeleteObject(f);
        for (auto b : {field_brush, section_brush}) if (b) DeleteObject(b);
    }
};

// Native controls keep text selection, accessibility names and tab navigation.
// The map and section chrome are painted behind them in one offscreen pass.
struct Controls {
    HWND w{};
    Fonts fonts;
    std::vector<HWND> details;
    bool property_controls{};
    HWND child(int id) const { return GetDlgItem(w, id); }
    void enabled(int id, bool on) const { if (auto c = child(id)) EnableWindow(c, on); }
    HWND control(int id, const wchar_t* type, const Text& s, int x, int y, int width, int h,
                 DWORD style, HFONT font) {
        HWND c = CreateWindowExW(0, type, s.c_str(), WS_CHILD | WS_VISIBLE | style, x, y, width, h, w,
                                 reinterpret_cast<HMENU>(INT_PTR(id)), GetModuleHandleW(nullptr), nullptr);
        if (!c) throw std::runtime_error("The mission editor could not create a control.");
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
        if (property_controls) details.push_back(c);
        return c;
    }
    void button(int id, const Text& title, int x, int y, int width, int h = 29) {
        control(id, L"BUTTON", title, x, y, width, h, WS_TABSTOP | BS_OWNERDRAW, fonts.medium);
    }
    void caption(const Text& title, int x, int y, int width, int h = 20, int id = -1) {
        control(id, L"STATIC", title, x, y, width, h, SS_NOPREFIX | SS_LEFT, fonts.small);
    }
    void edit(int id, const Text& initial, int x, int y, int width, int limit, int h = 26) {
        auto flags = h > 26 ? ES_MULTILINE | ES_AUTOVSCROLL | WS_VSCROLL | ES_WANTRETURN : ES_AUTOHSCROLL;
        auto c = control(id, L"EDIT", initial, x, y, width, h, WS_TABSTOP | WS_BORDER | flags, fonts.normal);
        SendMessageW(c, EM_SETLIMITTEXT, limit, 0);
        SendMessageW(c, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(5, 4));
    }
    void combo(int id, int x, int y, int width) {
        auto c = control(id, L"COMBOBOX", L"", x, y, width, 288,
                         WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS,
                         fonts.normal);
        SendMessageW(c, CB_SETITEMHEIGHT, WPARAM(-1), 22);
        SendMessageW(c, CB_SETDROPPEDWIDTH, std::max(230, width), 0);
    }
    void list(int id, int x, int y, int width, int h, int row_height = 26) {
        auto c = control(id, L"LISTBOX", L"", x, y, width, h, WS_TABSTOP | WS_VSCROLL | LBS_NOINTEGRALHEIGHT |
                         LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | LBS_NOTIFY, fonts.normal);
        SendMessageW(c, LB_SETITEMHEIGHT, 0, row_height);
    }
    int choice(int id) const { return int(SendDlgItemMessageW(w, id, CB_GETCURSEL, 0, 0)); }
    int row(int id) const { return int(SendDlgItemMessageW(w, id, LB_GETCURSEL, 0, 0)); }
    void select(int id, int index) const { SendDlgItemMessageW(w, id, CB_SETCURSEL, index, 0); }
    void option(int id, const Text& s) const {
        SendDlgItemMessageW(w, id, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s.c_str()));
    }
    void item(int id, const Text& s) const {
        SendDlgItemMessageW(w, id, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(s.c_str()));
    }
    void select_row(int id, int index) const { SendDlgItemMessageW(w, id, LB_SETCURSEL, index, 0); }
    void replace_row(int id, int index, const Text& s) const {
        auto c = child(id);
        if (!c || index < 0 || index >= SendMessageW(c, LB_GETCOUNT, 0, 0)) return;
        auto top = SendMessageW(c, LB_GETTOPINDEX, 0, 0);
        SendMessageW(c, LB_DELETESTRING, index, 0);
        SendMessageW(c, LB_INSERTSTRING, index, reinterpret_cast<LPARAM>(s.c_str()));
        SendMessageW(c, LB_SETCURSEL, index, 0);
        SendMessageW(c, LB_SETTOPINDEX, top, 0);
    }
    void clear_details() {
        for (HWND c : details) DestroyWindow(c);
        details.clear();
    }
    void paint_option(const DRAWITEMSTRUCT& draw) const {
        const bool is_list = draw.CtlType == ODT_LISTBOX;
        const bool selected = draw.itemState & ODS_SELECTED;
        RECT r = draw.rcItem;
        box(draw.hDC, r, selected ? active : field);
        if (draw.itemID == UINT(-1)) return;
        auto length = SendMessageW(draw.hwndItem, is_list ? LB_GETTEXTLEN : CB_GETLBTEXTLEN, draw.itemID, 0);
        if (length < 0) return;
        Text s(std::size_t(length) + 1, 0);
        SendMessageW(draw.hwndItem, is_list ? LB_GETTEXT : CB_GETLBTEXT, draw.itemID, reinterpret_cast<LPARAM>(s.data()));
        s.resize(std::size_t(length));
        if (selected && is_list) box(draw.hDC, {r.left, r.top, r.left + 3, r.bottom}, green);
        r.left += is_list ? 10 : 5;
        r.right -= 5;
        auto split = s.find(L'\n');
        if (split != s.npos) {
            label(draw.hDC, {r.left, r.top + 1, r.right, r.top + 21}, s.substr(0, split),
                  fonts.medium, selected ? green : ink);
            r.top += 20;
            label(draw.hDC, r, s.substr(split + 1), fonts.small, muted);
        } else label(draw.hDC, r, s, fonts.normal, selected ? green : ink);
    }
};

using Check = MissionCheckKind;
using Action = MissionActionKind;
enum class Parameter { none, time, region, unit, wave, objective, message, squad, route };
struct Type {
    const wchar_t* name;
    Parameter parameter;
    const wchar_t* description;
};
constexpr Type checks[]{
    {L"Mission starts", Parameter::none, L"Available from the first update. Any additional conditions still apply."},
    {L"Time reached", Parameter::time, L"The mission clock has reached this many seconds."},
    {L"Allies in region", Parameter::region, L"An allied unit is inside the region marked on the map."},
    {L"Enemies in region", Parameter::region, L"An enemy unit is inside the region marked on the map."},
    {L"Region clear of enemies", Parameter::region, L"No enemy units are inside the marked region."},
    {L"Unit destroyed", Parameter::unit, L"Choose a placement or reinforcement here, or pick one on the map."},
    {L"Objective complete", Parameter::objective, L"The selected objective has been completed."},
    {L"Objective failed", Parameter::objective, L"The selected objective has failed."},
    {L"All required objectives complete", Parameter::none, L"Optional objectives do not affect this check."},
    {L"Squad reached route end", Parameter::squad, L"The squad has finished a one-way route."}
};
constexpr Type actions[]{
    {L"Show objective", Parameter::objective, L"Reveal a hidden objective in the player's objectives list."},
    {L"Complete objective", Parameter::objective, L"Mark the selected objective as complete."},
    {L"Fail objective", Parameter::objective, L"Mark the selected objective as failed."},
    {L"Block region", Parameter::region, L"Prevent movement into the region marked on the map."},
    {L"Open region", Parameter::region, L"Remove a mission block from the selected region."},
    {L"Spawn wave", Parameter::wave, L"Deploy a reinforcement configured to wait for a trigger."},
    {L"Show message", Parameter::message, L"Display an instruction or report during the mission."},
    {L"Victory", Parameter::none, L"End the mission with a victory for the player."},
    {L"Defeat", Parameter::none, L"End the mission with a defeat for the player."},
    {L"Assign route", Parameter::squad, L"Send the squad along a named route, following its waypoints in order."},
    {L"Stop squad route", Parameter::squad, L"Cancel the squad's current route orders."}
};
static_assert(unsigned(Check::squad_route_complete) + 1 == std::size(checks));
static_assert(unsigned(Action::stop_squad) + 1 == std::size(actions));

struct MapObject {
    U32 id{};
    Cell cell{};
    Text title;
    bool wave{}, dormant{};
    Actor kind{};
};
std::vector<MapObject> map_objects(const Project& p) {
    std::vector<MapObject> items;
    items.reserve(p.placements.size() + p.waves.size());
    auto object = [](U32 id, Actor kind, Cell cell) {
        return L"#" + std::to_wstring(id) + L"   " + actor_name(kind) + L"   " + coords(cell);
    };
    for (const auto& u : p.placements)
        items.push_back({u.id, u.cell, object(u.id, u.kind, u.cell), false, false, u.kind});
    for (std::size_t i = 0; i < p.waves.size(); ++i) {
        auto& a = p.waves[i];
        auto id = wave_id(p, i);
        auto detail = a.at_tick < 0 ? L"Trigger wave" : L"Wave at " + seconds(a.at_tick) + L"s";
        items.push_back({id, a.entry, detail + L"   " + object(id, a.kind, a.entry), true, a.at_tick < 0, a.kind});
    }
    return items;
}
template<class T>
int by_id(const std::vector<T>& items, U32 id) {
    auto it = std::find_if(items.begin(), items.end(), [id](auto& item) { return item.id == id; });
    return it == items.end() ? -1 : int(it - items.begin());
}
template<class T>
U32 next_id(const std::vector<T>& items) {
    for (U32 id = 1; ; ++id) if (by_id(items, id) < 0) return id;
}
template<class T>
bool valid(const std::vector<T>& items, int i) { return i >= 0 && i < int(items.size()); }
int pinned(int i, std::size_t size) { return size ? std::clamp(i, 0, int(size) - 1) : -1; }
bool in_use(const MissionDocument& doc, Parameter type, U32 id, Text& name) {
    for (const auto& t : doc.triggers) {
        const auto matches = [&](const MissionCheck& c) {
            return c.target == id && checks[unsigned(c.kind)].parameter == type;
        };
        if (matches(t.event) || std::any_of(t.conditions.begin(), t.conditions.end(), matches) ||
            std::any_of(t.actions.begin(), t.actions.end(), [&](const MissionAction& a) {
                return (a.target == id && actions[unsigned(a.kind)].parameter == type) ||
                       (type == Parameter::route && a.kind == Action::assign_route && a.argument == id);
            })) {
            name = wide(t.name);
            return true;
        }
    }
    return false;
}
enum Id {
    undo = 2710, redo, verify, clear_mission, accept, tab_objectives, tab_triggers, add_entry,
    pick_object, draw_region, fit_view, region_list, add_region, locate_region, remove_region,
    region_name, region_bounds, target_list, locate_object, intro, records, move_up, move_down,
    duplicate, remove_entry, name_field, requirement, visibility, description, event_button,
    conditions, add_condition, edit_condition, delete_condition, action_list, add_action,
    edit_action, delete_action, prior_action, next_action, type_box, parameter_box,
    body, hold_time, time_field, apply_property, back, helper, status,
    tab_squads, tab_routes, members, add_member, remove_member, waypoints, place_waypoint,
    previous_point, next_point, remove_point, find_point, loop_route, argument_label, argument_box
};
enum class Page { objectives, triggers, squads, routes, event, condition, action };
enum class Tool { pick, region, waypoint };
struct Position {
    int objective{}, trigger{}, region{}, object{}, condition{}, action{};
    int squad{}, route{}, member{}, point{};
};
struct Revision {
    MissionDocument doc;
    Position selected;
};
struct Editor : Controls {
    const Project& project;
    std::optional<MissionDocument>& output;
    MissionDocument doc;
    std::vector<MapObject> objects;
    WorldView view;
    Camera camera;
    Position pos;
    Page page{Page::objectives};
    Tool tool{Tool::pick};
    bool syncing{true}, new_row{}, panning{}, drawing{}, changed{};
    int editing{};
    POINT pan{};
    Cell anchor{}, endpoint{};
    std::optional<Cell> hover;
    std::vector<Cell> painted;
    std::vector<U32> parameter_ids;
    // Project terrain is immutable while this dialog is open. Keep flood
    // fills out of the paint and mouse-move paths, including during a pan.
    std::vector<MissionRoute> checked_routes;
    std::vector<RouteGap> route_gaps;
    std::vector<Revision> history, future;
    Text feedback{L"Write the briefing and objectives, then add triggers to control the mission."};
    bool problem{};
    int width{}, h{}, right{}, rw{};
    RECT map{};
    Editor(const Project& p, std::optional<MissionDocument>& d, const SceneLook* look, const SpriteBank* sprites)
        : project(p), output(d), doc(d.value_or(MissionDocument{})), objects(map_objects(p)) {
        view.set_look(look);
        view.set_sprites(sprites);
    }
    bool properties() const { return page == Page::event || page == Page::condition || page == Page::action; }
    void check_routes() {
        if (checked_routes == doc.routes) return;
        route_gaps = find_route_gaps(project, doc);
        checked_routes = doc.routes;
    }
    const RouteGap* route_gap(U32 route, int destination = -1) const {
        for (const auto& gap : route_gaps)
            if (gap.route == route && (destination < 0 || gap.to == std::size_t(destination))) return &gap;
        return nullptr;
    }
    static Text gap_message(const RouteGap& gap) {
        return L"No path between waypoints " + std::to_wstring(gap.from+1) + L" and " +
               std::to_wstring(gap.to+1) + L". Move a waypoint or reconnect the terrain.";
    }
    int& entry_index() {
        if (page == Page::squads) return pos.squad;
        if (page == Page::routes) return pos.route;
        if (page == Page::objectives) return pos.objective;
        return pos.trigger;
    }
    std::string& entry_name(int i) {
        if (page == Page::squads) return doc.squads.at(i).name;
        if (page == Page::routes) return doc.routes.at(i).name;
        if (page == Page::objectives) return doc.objectives.at(i).title;
        return doc.triggers.at(i).name;
    }
    void clamp() {
        pos.region = pinned(pos.region, doc.regions.size());
        pos.object = pinned(pos.object, objects.size());
        pos.objective = pinned(pos.objective, doc.objectives.size());
        pos.trigger = pinned(pos.trigger, doc.triggers.size());
        pos.squad = pinned(pos.squad, doc.squads.size());
        pos.route = pinned(pos.route, doc.routes.size());
        pos.member = pos.squad < 0 ? -1 : pinned(pos.member, doc.squads[pos.squad].members.size());
        pos.point = pos.route < 0 ? -1 : pinned(pos.point, doc.routes[pos.route].points.size());
        if (tool == Tool::waypoint && (page != Page::routes || pos.route < 0)) tool = Tool::pick;
        if (pos.trigger >= 0) {
            auto& t = doc.triggers[pos.trigger];
            pos.condition = pinned(pos.condition, t.conditions.size());
            pos.action = pinned(pos.action, t.actions.size());
        }
    }
    void redraw() const { InvalidateRect(w, &map, FALSE); }
    void refresh_pointer() const {
        RECT r{map.left, 73, map.right, map.bottom};
        InvalidateRect(w, &r, FALSE);
    }
    void notify(Text message, bool warning = false) {
        feedback = std::move(message);
        problem = warning;
        RECT r{0, h - 45, width, h};
        InvalidateRect(w, &r, FALSE);
    }
    bool warn(const Text& s, int focus = 0) {
        notify(s, true);
        if (focus) SetFocus(child(focus));
        return false;
    }
    bool confirm(const Text& s) const {
        return MessageBoxW(w, s.c_str(), L"Mission designer", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
    }
    void checkpoint(int edit_id = 0) {
        if (edit_id && editing == edit_id) return;
        if (history.size() >= 40) history.erase(history.begin());
        history.push_back({doc, pos});
        future.clear();
        editing = edit_id;
        changed = true;
        enabled(undo, !properties());
        enabled(redo, false);
    }
    void travel(bool reverse) {
        auto& src = reverse ? history : future;
        auto& dst = reverse ? future : history;
        if (properties() || src.empty()) return;
        dst.push_back({std::move(doc), pos});
        doc = std::move(src.back().doc);
        pos = src.back().selected;
        src.pop_back();
        refresh();
        notify(reverse ? L"Undid the last change." : L"Redid the last change.");
    }
    Text reference(Parameter type, U32 id) const {
        if (type == Parameter::region) {
            if (auto i = by_id(doc.regions, id); i >= 0) return wide(doc.regions[i].name);
        } else if (type == Parameter::objective) {
            if (auto i = by_id(doc.objectives, id); i >= 0) return wide(doc.objectives[i].title);
        } else if (type == Parameter::squad) {
            if (auto i = by_id(doc.squads, id); i >= 0) return wide(doc.squads[i].name);
        } else if (type == Parameter::route) {
            if (auto i = by_id(doc.routes, id); i >= 0) return wide(doc.routes[i].name);
        } else if (auto i = by_id(objects, id); i >= 0) return objects[i].title;
        return L"Missing target #" + std::to_wstring(id);
    }
    Text summary(const MissionCheck& c) const {
        auto meta = checks[unsigned(c.kind)];
        Text s(meta.name);
        if (meta.parameter == Parameter::time) return s + L"   " + seconds(c.ticks) + L" s";
        if (meta.parameter != Parameter::none) s += L"   /   " + reference(meta.parameter, c.target);
        return s;
    }
    Text summary(const MissionAction& a) const {
        auto meta = actions[unsigned(a.kind)];
        Text s(meta.name);
        if (meta.parameter == Parameter::message) return s + L"   /   " + wide(a.text.substr(0, a.text.find('\n')));
        if (meta.parameter != Parameter::none) s += L"   /   " + reference(meta.parameter, a.target);
        if (a.kind == Action::assign_route) s += L"    →    " + reference(Parameter::route, a.argument);
        return s;
    }
    Text record(int i) const {
        if (page == Page::squads) {
            const auto& s = doc.squads[i];
            return numbered(s.id, s.name) + L"\n" + std::to_wstring(s.members.size()) +
                (s.members.size() == 1 ? L" member" : L" members");
        }
        if (page == Page::routes) {
            const auto& r = doc.routes[i];
            return numbered(r.id, r.name) + L"\n" + std::to_wstring(r.points.size()) +
                (r.points.size() == 1 ? L" waypoint" : L" waypoints") + (r.loop ? L"   ·   Loop" : L"   ·   Once") +
                (route_gap(r.id) ? L"   ·   Disconnected" : L"");
        }
        if (page == Page::objectives) {
            const auto& o = doc.objectives[i];
            Text kind = o.required ? L"Primary" : L"Optional";
            return std::to_wstring(i + 1) + L"    " + wide(o.title) + L"\n" + kind +
                   (o.initially_visible ? L"   ·   Visible at start" : L"   ·   Hidden at start");
        }
        const auto& t = doc.triggers[i];
        return std::to_wstring(i + 1) + L"    " + wide(t.name) + L"\n" + summary(t.event) +
               L"   ·   " + std::to_wstring(t.actions.size()) + (t.actions.size() == 1 ? L" action" : L" actions");
    }
    static Text numbered(U32 id, const std::string& name) {
        return L"#" + std::to_wstring(id) + L"   " + wide(name);
    }
    static Text multiline(const std::string& s) {
        Text result;
        for (auto c : wide(s)) {
            if (c == L'\n') result += L'\r';
            if (c != L'\r') result += c;
        }
        return result;
    }
    std::string value(int id) const {
        auto s = utf8(text(child(id)));
        std::erase(s, '\r');
        return s;
    }
    void setup() {
        SetWindowTextW(w, L"Mission designer  /  Switchyard Studio");
        MONITORINFO screen{sizeof(MONITORINFO)};
        GetMonitorInfoW(MonitorFromWindow(GetWindow(w, GW_OWNER), MONITOR_DEFAULTTONEAREST), &screen);
        const auto work = screen.rcWork;
        width = std::clamp(span(work) - 42, 948, 1256);
        h = std::clamp(height(work) - 56, 605, 772);
        RECT bounds{0, 0, width, h};
        AdjustWindowRectEx(&bounds, DWORD(GetWindowLongPtrW(w, GWL_STYLE)), FALSE, DWORD(GetWindowLongPtrW(w, GWL_EXSTYLE)));
        SetWindowPos(w, nullptr, work.left + (span(work) - span(bounds)) / 2,
                     work.top + (height(work) - height(bounds)) / 2, span(bounds), height(bounds), SWP_NOZORDER);
        rw = std::clamp(width * 46 / 100, 480, 575);
        right = width - rw - 22;
        map = {21, 111, right - 31, h - 217};
        view.fit_map(map, project, camera);
        button(undo, L"Undo", width-606, 17, 60);
        button(redo, L"Redo", width-540, 17, 60);
        button(clear_mission, L"Use built-in mission", width-466, 17, 149);
        button(verify, L"Check", width-305, 17, 73);
        button(accept, L"Apply mission", width-225, 17, 116);
        button(IDCANCEL, L"Cancel", width-102, 17, 81);
        const int x = map.left, y = map.bottom + 9, extent = span(map);
        button(pick_object, L"Pick unit", x, 74, 90);
        button(draw_region, L"Draw region", x+97, 74, 110);
        button(fit_view, L"Fit map", x+214, 74, 80);
        caption(L"Drag a region or click a unit. Wheel zooms. Middle drag pans.", x, y, extent);
        combo(region_list, x, y+23, extent-248);
        button(add_region, L"+ Region", x+extent-240, y+22, 87);
        button(locate_region, L"Find", x+extent-146, y+22, 58);
        button(remove_region, L"Delete", x+extent-81, y+22, 81);
        caption(L"Region name", x, y+61, 97);
        edit(region_name, L"", x+98, y+56, extent-258, mission_max_name);
        caption(L"", x+extent-151, y+61, 151, 22, region_bounds);
        caption(L"Units / waves", x, y+108, 97);
        combo(target_list, x+98, y+103, extent-187);
        button(locate_object, L"Find", x+extent-81, y+102, 81);
        for (const auto& o : objects) option(target_list, o.title);
        if (objects.empty()) option(target_list, L"No units or waves on this map");
        enabled(locate_object, !objects.empty());
        enabled(target_list, !objects.empty());
        refresh();
    }
    void paint_button(const DRAWITEMSTRUCT& draw) const {
        const auto id = draw.CtlID;
        const bool disabled = draw.itemState & ODS_DISABLED;
        const bool selected = (id == pick_object && tool == Tool::pick) ||
            (id == draw_region && tool == Tool::region) ||
            (id == place_waypoint && tool == Tool::waypoint) ||
            (id == tab_squads && page == Page::squads) ||
            (id == tab_routes && page == Page::routes) ||
            (id == tab_objectives && page == Page::objectives) ||
            (id == tab_triggers && page == Page::triggers);
        const bool primary = !disabled && (id == accept || id == apply_property);
        auto r = draw.rcItem;
        box(draw.hDC, r, disabled ? section : draw.itemState & ODS_SELECTED ? line :
            primary ? green : selected ? active : surface);
        box(draw.hDC, r, selected || primary ? green : line, true);
        if (draw.itemState & ODS_FOCUS) {
            InflateRect(&r, -2, -2);
            box(draw.hDC, r, gold, true);
        }
        InflateRect(&r, -3, 0);
        label(draw.hDC, r, text(draw.hwndItem), fonts.medium,
              disabled ? dim : primary ? charcoal : selected ? green : ink, DT_CENTER);
    }
    void paint() {
        PAINTSTRUCT ps{};
        HDC out = BeginPaint(w, &ps);
        HDC dc = CreateCompatibleDC(out);
        auto bitmap = CreateCompatibleBitmap(out, width, h);
        auto old = SelectObject(dc, bitmap);
        box(dc, {0, 0, width, h}, charcoal);
        box(dc, {10, 64, right-20, h-46}, section);
        box(dc, {right-11, 64, width-11, h-46}, section);
        label(dc, {20, 5, width-618, 34}, L"Mission designer", fonts.heading, ink);
        label(dc, {21, 33, width-618, 55}, wide(project.title) + L"    /    " +
              std::to_wstring(project.width) + L" × " + std::to_wstring(project.height), fonts.small, green);
        Text readout = drawing ? coords(anchor) + L" – " + coords(endpoint) : hover ? coords(*hover) : L"";
        label(dc, {map.left + 300, 74, map.right, 103}, readout, fonts.medium, gold, DT_RIGHT);
        RECT clip{};
        if (IntersectRect(&clip, &ps.rcPaint, &map)) {
            U32 selected = valid(objects, pos.object) ? objects[pos.object].id : 0;
            const bool squad_view = page == Page::squads || page == Page::routes || accepts(Parameter::squad);
            const auto bounds = squad_view && tool != Tool::region ? std::span<const Cell>{} : std::span<const Cell>(painted);
            view.draw(dc, map, project, nullptr, camera, hover, selected, false, false, bounds);
            if (squad_view && tool != Tool::region) draw_plan(dc);
            if (drawing) view.draw_brush_outline(dc, map, project, camera, anchor, endpoint, true);
            else if (tool == Tool::pick && valid(objects, pos.object) && objects[pos.object].wave) {
                const auto c = objects[pos.object].cell;
                view.draw_brush_outline(dc, map, project, camera, c, c, true);
            }
        }
        box(dc, {20, h-34, 23, h-14}, problem ? gold : green);
        label(dc, {35, h-44, width-18, h-4}, feedback, fonts.normal, problem ? gold : muted);
        BitBlt(out, 0, 0, width, h, dc, 0, 0, SRCCOPY);
        SelectObject(dc, old);
        DeleteObject(bitmap);
        DeleteDC(dc);
        EndPaint(w, &ps);
    }
    void draw_plan(HDC dc) const {
        auto mark = [&](Cell c, bool selected) {
            view.draw_brush_outline(dc, map, project, camera, c, c, true, selected);
        };
        if (page != Page::routes && valid(doc.squads, pos.squad)) {
            for (auto id : doc.squads[pos.squad].members) {
                auto index = by_id(objects, id);
                if (index >= 0) mark(objects[index].cell, index == pos.object);
            }
        }
        if (page != Page::routes && !(page == Page::action && choice(type_box) == int(Action::assign_route))) return;
        if (!valid(doc.routes, pos.route)) return;
        const auto& route = doc.routes[pos.route];
        const auto& points = route.points;
        for (int i = 0; i < int(points.size()); ++i) {
            if (i || (route.loop && points.size() > 1)) {
                auto start = i == 0 ? points.back() : points[i-1];
                view.draw_brush_outline(dc, map, project, camera, start, points[i], false, route_gap(route.id, i) != nullptr);
            }
            mark(points[i], i == pos.point);
        }
    }
    void choose_tool(Tool t) {
        tool = t;
        InvalidateRect(child(pick_object), nullptr, FALSE);
        InvalidateRect(child(draw_region), nullptr, FALSE);
        if (auto place = child(place_waypoint)) InvalidateRect(place, nullptr, FALSE);
        redraw();
    }
    void region_options() const {
        SendDlgItemMessageW(w, region_list, CB_RESETCONTENT, 0, 0);
        for (const auto& r : doc.regions) option(region_list, numbered(r.id, r.name));
        if (doc.regions.empty()) option(region_list, L"No regions");
        select(region_list, std::max(0, pos.region));
    }
    void map_fields() {
        const bool was_syncing = std::exchange(syncing, true);
        const bool found = valid(doc.regions, pos.region);
        region_options();
        select(target_list, std::max(0, pos.object));
        for (int id : {region_name, locate_region, remove_region, region_list}) enabled(id, found);
        enabled(add_region, doc.regions.size() < mission_max_regions);
        painted.clear();
        if (found) {
            auto& r = doc.regions[pos.region];
            if (project.contains(r.from) && project.contains(r.to)) painted = map_rectangle(r.from, r.to);
            const auto title = wide(r.name);
            if (text(child(region_name)) != title) SetWindowTextW(child(region_name), title.c_str());
            SetWindowTextW(child(region_bounds), (coords(r.from) + L" – " + coords(r.to)).c_str());
        } else {
            SetWindowTextW(child(region_name), L"");
            SetWindowTextW(child(region_bounds), L"");
        }
        syncing = was_syncing;
        redraw();
    }
    void refresh(int focus = 0) {
        syncing = true;
        editing = 0;
        clamp();
        if (page == Page::routes || page == Page::action) check_routes();
        clear_details();
        map_fields();
        enabled(undo, !properties() && !history.empty());
        enabled(redo, !properties() && !future.empty());
        for (int id : {verify, accept, clear_mission}) enabled(id, !properties());
        property_controls = true;
        if (properties()) build_property();
        else build_entries();
        property_controls = false;
        syncing = false;
        if (focus && child(focus)) SetFocus(child(focus));
        InvalidateRect(w, nullptr, FALSE);
    }
    void build_entries() {
        const bool goals = page == Page::objectives, squads = page == Page::squads, routes = page == Page::routes;
        const int x = right, y = 74, count = int(goals ? doc.objectives.size() : squads ? doc.squads.size() :
                                               routes ? doc.routes.size() : doc.triggers.size());
        const int selected = entry_index();
        const Text noun = goals ? L"Objective" : squads ? L"Squad" : routes ? L"Route" : L"Trigger";
        const int tab = (rw - 106) / 4;
        button(tab_objectives, L"Objectives", x, y, tab-4);
        button(tab_triggers, L"Triggers", x+tab, y, tab-4);
        button(tab_squads, L"Squads", x+2*tab, y, tab-4);
        button(tab_routes, L"Routes", x+3*tab, y, tab-4);
        button(add_entry, L"+ " + noun, x+4*tab+3, y, rw-4*tab-3);
        const bool room = count < (goals ? mission_max_objectives : squads ? mission_max_squads :
                                    routes ? mission_max_routes : mission_max_triggers);
        enabled(add_entry, room);
        int top = 111;
        const int rows = h >= 700 ? 3 : 2;
        list(records, x, top, rw, rows*42, 42);
        for (int i = 0; i < count; ++i) item(records, record(i));
        if (count == 0) {
            item(records, goals ? L"No objectives yet\nChoose + Objective to set a primary or optional task." :
                          squads ? L"No squads yet\nChoose + Squad to group mobile units and reinforcements." :
                          routes ? L"No routes yet\nChoose + Route to draw a path across the map." :
                                  L"No triggers yet\nChoose + Trigger to connect an event to one or more actions.");
            enabled(records, false);
        } else select_row(records, selected);
        top += rows*42 + 7;
        button(move_up, L"Move up", x, top, 93, 26);
        button(move_down, L"Move down", x+99, top, 102, 26);
        button(duplicate, L"Duplicate", x+207, top, 101, 26);
        button(remove_entry, goals ? L"Delete objective" : squads ? L"Delete squad" : routes ? L"Delete route" :
               L"Delete trigger", x+rw-143, top, 143, 26);
        enabled(move_up, selected > 0);
        enabled(move_down, selected >= 0 && selected+1 < count);
        enabled(duplicate, selected >= 0 && room);
        enabled(remove_entry, selected >= 0);
        top += 35;
        if (selected >= 0) {
            caption(goals ? L"Objective title" : noun + L" name", x, top+4, 104);
            edit(name_field, wide(entry_name(selected)), x+108, top, rw-108, mission_max_name);
            top += 35;
        }
        if (goals) build_objective(top);
        else if (squads) build_squad(top);
        else if (routes) build_route(top);
        else if (selected >= 0) build_trigger(top);
        else caption(L"Each trigger runs once, in list order. Use Victory and Defeat actions to end the mission."
                     L"\r\n\r\nChoose + Trigger to start with a Mission starts event. Change it to a map region, "
                     L"a timer, a destroyed unit or an objective state.", x, top+15, rw-3, 150);
    }
    void build_squad(int top) {
        const int x = right;
        caption(L"Pick a mobile unit on the map or choose a unit or wave from the list below it. "
                L"Use Assign route in a trigger to give the squad orders.", x, top+3, rw, 49);
        if (pos.squad < 0) return;
        top += 56;
        const auto& ids = doc.squads[pos.squad].members;
        button(add_member, L"+ Selected unit or wave", x, top, 194);
        button(remove_member, L"Remove member", x+rw-149, top, 149);
        enabled(add_member, !objects.empty() && ids.size() < mission_max_squad_members);
        enabled(remove_member, !ids.empty());
        top += 37;
        list(members, x, top, rw, h-61-top);
        for (U32 id : ids) item(members, reference(Parameter::unit, id));
        if (ids.empty()) {
            item(members, L"No members selected");
            enabled(members, false);
        } else select_row(members, pos.member);
    }
    void build_route(int top) {
        const int x = right;
        const auto* gap = pos.route >= 0 ? route_gap(doc.routes[pos.route].id) : nullptr;
        caption(gap ? gap_message(*gap) + L" Gates and units are ignored." :
                L"Click dry cells on the map to append waypoints. Lines show their order. "
                L"Units find a path between points during play.", x, top+3, rw, 49);
        if (pos.route < 0) return;
        const auto& route = doc.routes[pos.route];
        top += 56;
        button(place_waypoint, L"Place waypoints", x, top, 153);
        combo(loop_route, x+163, top, rw-163);
        option(loop_route, L"Once  /  Stop at the last point");
        option(loop_route, L"Loop  /  Return to the first point");
        select(loop_route, route.loop ? 1 : 0);
        top += 38;
        list(waypoints, x, top, rw, h-98-top);
        for (int i = 0; i < int(route.points.size()); ++i) {
            auto row_text = std::to_wstring(i+1) + L"    /    " + coords(route.points[i]);
            if (auto leg = route_gap(route.id, i)) row_text += L"    ·    No path from " + std::to_wstring(leg->from+1);
            item(waypoints, row_text);
        }
        if (route.points.empty()) {
            item(waypoints, L"Click on the map to place the first waypoint.");
            enabled(waypoints, false);
        } else select_row(waypoints, pos.point);
        button(previous_point, L"Move up", x, h-90, 87);
        button(next_point, L"Move down", x+94, h-90, 99);
        button(find_point, L"Find", x+200, h-90, 67);
        button(remove_point, L"Remove waypoint", x+rw-152, h-90, 152);
        point_buttons();
    }
    void point_buttons() const {
        if (!valid(doc.routes, pos.route)) return;
        enabled(previous_point, pos.point > 0);
        enabled(next_point, pos.point >= 0 && pos.point+1 < int(doc.routes[pos.route].points.size()));
        enabled(remove_point, pos.point >= 0);
        enabled(find_point, pos.point >= 0);
    }
    void build_objective(int top) {
        const int x = right;
        if (pos.objective >= 0) {
            const auto& o = doc.objectives[pos.objective];
            int first = (rw - 8) / 2;
            combo(requirement, x, top, first);
            option(requirement, L"Primary objective"); option(requirement, L"Optional objective");
            select(requirement, o.required ? 0 : 1);
            combo(visibility, x+first+8, top, rw-first-8);
            option(visibility, L"Visible at start"); option(visibility, L"Hidden at start");
            select(visibility, o.initially_visible ? 0 : 1);
            top += 36;
            caption(L"Objective description", x, top, rw);
            top += 20;
            int depth = std::max(56, (h - 107 - top) / 2);
            edit(description, multiline(o.description), x, top, rw, mission_max_text, depth);
            top += depth + 9;
        }
        caption(L"Mission briefing", x, top, rw);
        top += 20;
        edit(intro, multiline(doc.briefing), x, top, rw, mission_max_text, std::min(138, h - 57 - top));
        if (pos.objective < 0)
            caption(L"Use triggers to show, complete or fail each objective. Choose a Victory or Defeat action "
                     L"to decide when play ends.", x, top+149, rw, 68);
    }
    void build_trigger(int top) {
        const auto& t = doc.triggers[pos.trigger];
        const int x = right;
        button(event_button, L"WHEN    /    " + summary(t.event) +
               (t.hold_ticks ? L"    ·    Hold " + seconds(t.hold_ticks) + L" s" : L"") + L"      ›", x, top, rw, 33);
        top += 41;
        auto group = [&](bool effects, int depth) {
            const int id = effects ? action_list : conditions;
            const int selected = effects ? pos.action : pos.condition;
            const int count = int(effects ? t.actions.size() : t.conditions.size());
            caption(effects ? L"THEN   /   In order" : L"IF   /   All conditions", x, top+4, effects ? 115 : 131);
            int base = x + rw - 261;
            if (effects) {
                button(prior_action, L"Up", base-100, top, 42, 25);
                button(next_action, L"Down", base-53, top, 48, 25);
                enabled(prior_action, selected > 0);
                enabled(next_action, selected >= 0 && selected+1 < count);
            }
            const int add = effects ? add_action : add_condition;
            const int modify = effects ? edit_action : edit_condition;
            const int remove = effects ? delete_action : delete_condition;
            button(add, effects ? L"+ Action" : L"+ Condition", base, top, 105, 25);
            button(modify, L"Edit", base+111, top, 65, 25);
            button(remove, L"Remove", base+182, top, 79, 25);
            enabled(add, count < (effects ? mission_max_actions : mission_max_conditions));
            enabled(modify, selected >= 0); enabled(remove, selected >= 0);
            top += 30;
            list(id, x, top, rw, depth);
            for (int i = 0; i < count; ++i)
                item(id, std::to_wstring(i+1) + L"    " + (effects ? summary(t.actions[i]) : summary(t.conditions[i])));
            if (count) select_row(id, selected);
            else {
                item(id, effects ? L"Add an action to make this trigger work." : L"No additional conditions");
                enabled(id, false);
            }
            top += depth + 7;
        };
        const int available = h - top - 124;
        const int first = std::max(31, available * 4 / 10);
        group(false, first);
        group(true, available-first);
    }
    Type current_type() const {
        const auto kind = std::max(0, choice(type_box));
        return page == Page::action ? actions[kind] : checks[kind];
    }
    U32 parameter_id() const {
        const auto i = choice(parameter_box);
        return valid(parameter_ids, i) ? parameter_ids[i] : 0;
    }
    void show_reference() {
        if (!properties() || !parameter_id()) return;
        switch (current_type().parameter) {
        case Parameter::region:
            if (!valid(doc.regions, pos.region) || doc.regions[pos.region].id != parameter_id()) {
                pos.region = by_id(doc.regions, parameter_id());
                map_fields();
            }
            choose_tool(Tool::region); break;
        case Parameter::unit: case Parameter::wave:
            pos.object = by_id(objects, parameter_id());
            select(target_list, pos.object);
            choose_tool(Tool::pick); break;
        case Parameter::squad:
            pos.squad = by_id(doc.squads, parameter_id());
            choose_tool(Tool::pick); break;
        default: break;
        }
    }
    // The parameter combo always stores stable IDs separately from its labels.
    // Reordering or renaming an objective never changes any of its references.
    void parameters(U32 preferred = 0, U32 route = 0) {
        const auto meta = current_type();
        const auto param = meta.parameter;
        const bool references = param == Parameter::unit || param == Parameter::wave ||
                                param == Parameter::region || param == Parameter::objective || param == Parameter::squad;
        const bool assignment = page == Page::action && choice(type_box) == int(Action::assign_route);
        if (page == Page::action) {
            ShowWindow(child(argument_label), assignment ? SW_SHOW : SW_HIDE);
            ShowWindow(child(argument_box), assignment ? SW_SHOW : SW_HIDE);
        }
        ShowWindow(child(parameter_box), references ? SW_SHOW : SW_HIDE);
        ShowWindow(child(time_field), param == Parameter::time ? SW_SHOW : SW_HIDE);
        ShowWindow(child(body), param == Parameter::message ? SW_SHOW : SW_HIDE);
        SendDlgItemMessageW(w, parameter_box, CB_RESETCONTENT, 0, 0);
        parameter_ids.clear();
        int selected = 0;
        auto push = [&](U32 id, const Text& title) {
            if (id == preferred) selected = int(parameter_ids.size());
            parameter_ids.push_back(id);
            option(parameter_box, title);
        };
        Text title;
        Text hint = meta.description;
        switch (param) {
        case Parameter::time: title = L"Mission time in seconds"; break;
        case Parameter::message: title = L"Message to the player"; break;
        case Parameter::region:
            title = L"Map region";
            if (!preferred && valid(doc.regions, pos.region)) preferred = doc.regions[pos.region].id;
            for (const auto& r : doc.regions) push(r.id, numbered(r.id, r.name));
            if (parameter_ids.empty()) hint = L"Choose + Region on the left, name the area and drag on the map.";
            break;
        case Parameter::unit: case Parameter::wave:
            title = param == Parameter::unit ? L"Unit or wave" : L"Trigger-only wave";
            if (!preferred && valid(objects, pos.object)) preferred = objects[pos.object].id;
            for (const auto& a : objects) if (param == Parameter::unit || a.dormant) push(a.id, a.title);
            if (parameter_ids.empty()) hint = param == Parameter::unit ?
                L"Use the main map editor to place a unit or configure a wave first." :
                L"Set a wave to Trigger only in the mission setup, then return here.";
            break;
        case Parameter::objective:
            title = L"Objective";
            if (!preferred && valid(doc.objectives, pos.objective)) preferred = doc.objectives[pos.objective].id;
            for (const auto& o : doc.objectives) push(o.id, numbered(o.id, o.title));
            if (parameter_ids.empty()) hint = L"Return to the Objectives tab and add an objective first.";
            break;
        case Parameter::squad:
            title = L"Squad";
            if (!preferred && valid(doc.squads, pos.squad)) preferred = doc.squads[pos.squad].id;
            for (const auto& s : doc.squads) push(s.id, numbered(s.id, s.name));
            if (assignment) {
                SendDlgItemMessageW(w, argument_box, CB_RESETCONTENT, 0, 0);
                for (const auto& r : doc.routes) option(argument_box, numbered(r.id, r.name));
                if (route) pos.route = by_id(doc.routes, route);
                if (doc.routes.empty()) {
                    hint = L"Return to the Routes tab and add a route first.";
                    option(argument_box, L"No available routes");
                }
                enabled(argument_box, !doc.routes.empty());
                select(argument_box, std::max(0, pos.route));
            }
            if (parameter_ids.empty()) hint = L"Return to the Squads tab and add a squad first.";
            break;
        default: break;
        }
        if (references) {
            if (parameter_ids.empty()) option(parameter_box, L"No available targets");
            select(parameter_box, selected);
            enabled(parameter_box, !parameter_ids.empty());
            show_reference();
        }
        SetWindowTextW(child(status), title.c_str());
        SetWindowTextW(child(helper), hint.c_str());
        enabled(apply_property, (!references || !parameter_ids.empty()) && (!assignment || !doc.routes.empty()));
        redraw();
    }
    void build_property() {
        const auto& t = doc.triggers[pos.trigger];
        const bool event = page == Page::event, effect = page == Page::action;
        const int x = right;
        const Text what = effect ? L"action" : event ? L"event" : L"condition";
        button(back, L"‹  Back to trigger", x, 74, 145);
        caption(L"TRIGGER   /   " + wide(t.name), x+160, 81, rw-160, 20);
        caption((new_row ? L"Add " : L"Edit ") + what, x, 124, rw);
        combo(type_box, x, 146, rw);
        U32 selected{}, route{};
        int clock = ticks_per_second;
        std::string message;
        if (effect) {
            const auto a = new_row ? MissionAction{} : t.actions[pos.action];
            for (auto& entry : actions) option(type_box, entry.name);
            select(type_box, int(a.kind));
            selected = a.target;
            route = a.argument;
            message = a.text;
        } else {
            const auto c = event ? t.event : new_row ? MissionCheck{Check::allies_in_region} :
                                                        t.conditions[pos.condition];
            for (auto& entry : checks) option(type_box, entry.name);
            select(type_box, int(c.kind));
            selected = c.target;
            if (c.ticks > 0) clock = c.ticks;
        }
        caption(L"", x, 186, rw, 48, helper);
        caption(L"", x, 241, rw, 21, status);
        combo(parameter_box, x, 263, rw);
        edit(time_field, seconds(clock), x, 263, 161, 10);
        edit(body, multiline(message), x, 263, rw, mission_max_text, std::min(h - 421, 205));
        if (effect) {
            caption(L"Route", x, 310, rw, 21, argument_label);
            combo(argument_box, x, 332, rw);
        }
        if (event) {
            caption(L"Hold time in seconds", x, 328, rw);
            edit(hold_time, seconds(t.hold_ticks), x, 350, 161, 10);
            caption(L"Keep the event and all conditions true for this long. Use 0 for immediate activation.",
                    x, 391, rw, 50);
        }
        caption(L"Each trigger runs once. Its actions run in the order shown.", x, h-132, rw, 26);
        button(apply_property, (new_row ? L"Add " : L"Save ") + what, x, h-98, rw, 35);
        parameters(selected, route);
    }
    void open_property(Page kind, bool create = false) {
        if (page != Page::triggers || !valid(doc.triggers, pos.trigger)) return;
        const auto& t = doc.triggers[pos.trigger];
        if (kind == Page::action && (create ? t.actions.size() >= mission_max_actions : !valid(t.actions, pos.action))) return;
        if (kind == Page::condition &&
            (create ? t.conditions.size() >= mission_max_conditions : !valid(t.conditions, pos.condition))) return;
        new_row = create;
        page = kind;
        refresh(type_box);
        notify(L"Select the type and its target, then save this row. Back discards the pending row.");
    }
    void finish_property(bool save) {
        const bool is_action = page == Page::action, event = page == Page::event;
        if (save) {
            const auto property = current_type().parameter;
            if (choice(type_box) < 0) { warn(L"Select a type first.", type_box); return; }
            const auto target = parameter_id();
            if ((property == Parameter::wave || property == Parameter::unit || property == Parameter::region ||
                 property == Parameter::objective || property == Parameter::squad) && target == 0) {
                warn(L"Choose an existing target for this row.", parameter_box); return;
            }
            auto& t = doc.triggers[pos.trigger];
            if (is_action) {
                MissionAction a{Action(choice(type_box)), target, {}};
                if (a.kind == Action::assign_route) {
                    int route = choice(argument_box);
                    if (!valid(doc.routes, route)) { warn(L"Choose a route first.", argument_box); return; }
                    a.argument = doc.routes[route].id;
                }
                if (property == Parameter::message) {
                    a.text = value(body);
                    if (a.text.find_first_not_of(" \n\t") == a.text.npos || a.text.size() > mission_max_text) {
                        warn(L"Enter a message of 1 to 500 UTF-8 bytes.", body); return;
                    }
                }
                checkpoint();
                if (new_row) { pos.action = int(t.actions.size()); t.actions.push_back(std::move(a)); }
                else t.actions[pos.action] = std::move(a);
            } else {
                MissionCheck check{Check(choice(type_box)), target, 0};
                if (property == Parameter::time) {
                    const auto time = parse_time(text(child(time_field)));
                    if (!time || *time < 1 || *time > 86400*ticks_per_second) {
                        warn(L"Use 0.05 to 86400 seconds in steps of 0.05.", time_field); return;
                    }
                    check.ticks = *time;
                }
                if (event) {
                    const auto time = parse_time(text(child(hold_time)));
                    if (!time || *time > 86400*ticks_per_second) {
                        warn(L"Hold for 0 to 86400 seconds in steps of 0.05.", hold_time); return;
                    }
                    checkpoint();
                    t.event = check; t.hold_ticks = *time;
                } else {
                    checkpoint();
                    if (new_row) { pos.condition = int(t.conditions.size()); t.conditions.push_back(check); }
                    else t.conditions[pos.condition] = check;
                }
            }
        }
        page = Page::triggers;
        refresh(event ? event_button : is_action ? add_action : add_condition);
        notify(save ? L"Trigger updated. Apply mission to keep this edit in Studio." : L"Returned to the trigger.");
    }
    bool accepts(Parameter type) const { return properties() && current_type().parameter == type; }
    void pick_target(int i) {
        if (!valid(objects, i)) return;
        pos.object = i;
        select(target_list, i);
        choose_tool(Tool::pick);
        const auto& object = objects[i];
        if (accepts(Parameter::wave) && !object.dormant) {
            warn(L"Choose a Trigger only wave to deploy it here."); return;
        }
        if (accepts(Parameter::wave) || accepts(Parameter::unit)) {
            auto it = std::find(parameter_ids.begin(), parameter_ids.end(), object.id);
            if (it != parameter_ids.end()) select(parameter_box, int(it - parameter_ids.begin()));
        }
        notify(L"Selected   /   " + object.title);
    }
    void pick_region(int i) {
        if (!valid(doc.regions, i)) return;
        pos.region = i;
        map_fields();
        if (accepts(Parameter::region)) parameters(doc.regions[i].id);
        choose_tool(Tool::region);
        notify(L"Drag on the map to redraw the selected region. Both end cells are included.");
    }
    void create_region(Cell from, Cell to) {
        if (doc.regions.size() >= mission_max_regions) { warn(L"Use up to 64 regions."); return; }
        checkpoint();
        const auto id = next_id(doc.regions);
        doc.regions.push_back({id, "Region " + std::to_string(id), from, to});
        pick_region(int(doc.regions.size()) - 1);
        SetFocus(child(region_name));
        SendDlgItemMessageW(w, region_name, EM_SETSEL, 0, -1);
    }
    void erase_region() {
        if (!valid(doc.regions, pos.region)) return;
        Text name;
        if (in_use(doc, Parameter::region, doc.regions[pos.region].id, name)) {
            warn(L"Remove this region from trigger “" + name + L"” before deleting it."); return;
        }
        checkpoint();
        doc.regions.erase(doc.regions.begin() + pos.region);
        pos.region = pinned(pos.region, doc.regions.size());
        map_fields();
        if (accepts(Parameter::region)) parameters();
        notify(L"Region removed.");
    }
    void focus_on(Cell c) {
        camera = {};
        view.center_cell(map, project, camera, c);
        redraw();
    }
    void append_member() {
        if (!valid(objects, pos.object) || !valid(doc.squads, pos.squad)) return;
        const auto& object = objects[pos.object];
        auto& ids = doc.squads[pos.squad].members;
        if (!default_actor_stats(object.kind).speed) {
            warn(L"Select a mobile unit or wave. Structures and trains cannot join squads."); return;
        }
        if (std::find(ids.begin(), ids.end(), object.id) != ids.end()) {
            warn(L"This unit already belongs to the selected squad."); return;
        }
        if (ids.size() >= mission_max_squad_members) { warn(L"Each squad can have up to 32 members."); return; }
        checkpoint();
        pos.member = int(ids.size());
        ids.push_back(object.id);
        choose_tool(Tool::pick);
        refresh(members);
        notify(L"Added   /   " + object.title);
    }
    void append_waypoint(Cell cell) {
        if (!valid(doc.routes, pos.route)) return;
        if (!project.contains(cell) || project.terrain.at(project.index(cell)).tile == Tile::water) {
            warn(L"Choose dry ground for each waypoint."); return;
        }
        auto& points = doc.routes[pos.route].points;
        if (points.size() >= mission_max_waypoints) { warn(L"Each route can have up to 32 waypoints."); return; }
        checkpoint();
        pos.point = int(points.size());
        points.push_back(cell);
        refresh(waypoints);
        notify(L"Waypoint " + std::to_wstring(points.size()) + L"   /   " + coords(cell) +
               L"     ·     Click another dry cell to extend the route.");
    }
    bool mouse(UINT msg, WPARAM wp, LPARAM lp) {
        POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (msg == WM_MOUSEWHEEL) ScreenToClient(w, &pt);
        const bool inside = PtInRect(&map, pt);
        if (msg == WM_CAPTURECHANGED || msg == WM_CANCELMODE || msg == WM_RBUTTONDOWN) {
            if (!panning && !drawing) return false;
            panning = drawing = false;
            if (GetCapture() == w) ReleaseCapture();
            refresh_pointer();
            return true;
        }
        if (msg == WM_MBUTTONDOWN && inside && !drawing) {
            pan = pt; panning = true;
            SetCapture(w);
            return true;
        }
        if (msg == WM_MBUTTONUP && panning) {
            panning = false;
            ReleaseCapture();
            return true;
        }
        if (msg == WM_MOUSEWHEEL && inside && !drawing) {
            view.zoom_at(map, project, camera, pt, GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA);
            hover = view.pick(map, project, camera, pt);
            refresh_pointer();
            return true;
        }
        if (msg == WM_MOUSEMOVE) {
            if (panning) {
                camera.pan_x = std::clamp<int>(camera.pan_x + pt.x - pan.x, -50000, 50000);
                camera.pan_y = std::clamp<int>(camera.pan_y + pt.y - pan.y, -50000, 50000);
                pan = pt;
            }
            auto next = view.pick(map, project, camera, pt);
            if (next != hover || panning) {
                hover = next;
                if (drawing && next) endpoint = *next;
                refresh_pointer();
            }
            return inside || panning || drawing;
        }
        if (msg == WM_LBUTTONDOWN && inside && !panning) {
            if (view.center_from_map(map, project, camera, pt)) { redraw(); return true; }
            hover = view.pick(map, project, camera, pt);
            if (tool == Tool::waypoint && page == Page::routes) {
                if (hover) append_waypoint(*hover);
                return true;
            }
            if (tool == Tool::region) {
                if (!hover) return false;
                drawing = true;
                anchor = endpoint = *hover;
                SetCapture(w);
                refresh_pointer();
                return true;
            }
            const bool wave = accepts(Parameter::wave);
            int index = wave ? -1 : by_id(objects, view.pick_unit(map, project, nullptr, camera, pt));
            if (index < 0 && hover) {
                for (int i=0; i<int(objects.size()); ++i)
                    if (objects[i].cell == *hover && (!wave || objects[i].dormant)) { index = i; break; }
            }
            if (index >= 0) pick_target(index);
            else if (hover && !wave) {
                for (int i=0; i<int(doc.regions.size()); ++i)
                    if (doc.regions[i].contains(*hover)) { pick_region(i); break; }
            }
            return true;
        }
        if (msg == WM_LBUTTONUP && drawing) {
            drawing = false;
            ReleaseCapture();
            if (auto at = view.pick(map, project, camera, pt)) endpoint = *at;
            const Cell from{std::min(anchor.x, endpoint.x), std::min(anchor.y, endpoint.y)};
            const Cell to{std::max(anchor.x, endpoint.x), std::max(anchor.y, endpoint.y)};
            if (valid(doc.regions, pos.region)) {
                auto& r = doc.regions[pos.region];
                if (r.from != from || r.to != to) {
                    checkpoint();
                    r.from = from;
                    r.to = to;
                }
                map_fields();
            } else create_region(from, to);
            notify(L"Region   /   " + coords(from) + L" – " + coords(to) + L"    ·    " +
                   std::to_wstring(to.x-from.x+1) + L" × " + std::to_wstring(to.y-from.y+1) + L" cells");
            refresh_pointer();
            return true;
        }
        return false;
    }
    void edit_text(int id) {
        std::string* destination{};
        if (id == intro) destination = &doc.briefing;
        else if (id == region_name && valid(doc.regions, pos.region)) destination = &doc.regions[pos.region].name;
        else if (id == name_field && !properties() && entry_index() >= 0) destination = &entry_name(entry_index());
        else if (id == description && page == Page::objectives && valid(doc.objectives, pos.objective))
            destination = &doc.objectives[pos.objective].description;
        if (!destination) return;
        auto next = value(id);
        if (next == *destination) return;
        checkpoint(id);
        *destination = std::move(next);
        if (id == name_field) {
            const int i = entry_index();
            replace_row(records, i, record(i));
        } else if (id == region_name) {
            region_options();
            if (accepts(Parameter::region)) parameters(doc.regions[pos.region].id);
            if (page == Page::triggers) {
                for (int i = 0; i < int(doc.triggers.size()); ++i) {
                    if (checks[unsigned(doc.triggers[i].event.kind)].parameter == Parameter::region)
                        replace_row(records, i, record(i));
                }
                select_row(records, pos.trigger);
                if (valid(doc.triggers, pos.trigger)) trigger_labels();
            }
        }
    }
    void trigger_labels() {
        const auto& t = doc.triggers[pos.trigger];
        const Text title = L"WHEN    /    " + summary(t.event) +
            (t.hold_ticks ? L"    ·    Hold " + seconds(t.hold_ticks) + L" s" : L"") + L"      ›";
        SetWindowTextW(child(event_button), title.c_str());
        for (int i = 0; i < int(t.conditions.size()); ++i)
            replace_row(conditions, i, std::to_wstring(i+1) + L"    " + summary(t.conditions[i]));
        for (int i = 0; i < int(t.actions.size()); ++i)
            replace_row(action_list, i, std::to_wstring(i+1) + L"    " + summary(t.actions[i]));
        select_row(conditions, pos.condition);
        select_row(action_list, pos.action);
    }
    void entry_command(int id) {
        const bool goals = page == Page::objectives, squads = page == Page::squads, routes = page == Page::routes;
        auto insert = [&](auto& items, int& i, int max_count, const char* base) {
            using Entry = typename std::decay_t<decltype(items)>::value_type;
            if (int(items.size()) >= max_count || (id == duplicate && !valid(items, i))) return;
            checkpoint();
            auto result = id == duplicate ? items[i] : Entry{};
            result.id = next_id(items);
            auto title = std::string(base) + std::to_string(result.id);
            if constexpr (std::is_same_v<Entry, MissionObjective>) result.title = title;
            else result.name = title;
            i = id == duplicate ? i + 1 : int(items.size());
            items.insert(items.begin() + i, std::move(result));
            if (squads) { pos.member = 0; choose_tool(Tool::pick); }
            else if (routes) { pos.point = 0; choose_tool(Tool::waypoint); }
            else if (!goals) pos.action = pos.condition = 0;
            refresh(name_field);
            SendDlgItemMessageW(w, name_field, EM_SETSEL, 0, -1);
            notify(squads ? L"Select a unit on the map or pick a wave below it. Choose + Selected unit or wave to add it." :
                   routes ? L"Click dry cells in sequence to place waypoints. Choose Once or Loop." :
                   goals ? L"Choose the priority and visibility. Triggers set objective status during play." :
                           L"Choose WHEN to change the event. Add a condition if needed and at least one action.");
        };
        if (id == add_entry || id == duplicate) {
            if (goals) insert(doc.objectives, pos.objective, mission_max_objectives, "Objective ");
            else if (squads) insert(doc.squads, pos.squad, mission_max_squads, "Squad ");
            else if (routes) insert(doc.routes, pos.route, mission_max_routes, "Route ");
            else insert(doc.triggers, pos.trigger, mission_max_triggers, "Trigger ");
            return;
        }
        if (id == remove_entry && entry_index() >= 0 && (goals || squads || routes)) {
            Text name;
            auto type = goals ? Parameter::objective : squads ? Parameter::squad : Parameter::route;
            auto target = goals ? doc.objectives[pos.objective].id : squads ? doc.squads[pos.squad].id : doc.routes[pos.route].id;
            if (in_use(doc, type, target, name)) {
                warn(L"Remove this reference from trigger “" + name + L"” before deleting it."); return;
            }
        }
        auto reorder = [&](auto& items, int& i, int focus) {
            if (!valid(items, i)) return;
            if (id == remove_entry || id == delete_condition || id == delete_action || id == remove_member || id == remove_point) {
                checkpoint();
                items.erase(items.begin() + i);
            } else {
                const int other = i + ((id == move_up || id == prior_action || id == previous_point) ? -1 : 1);
                if (!valid(items, other)) return;
                checkpoint();
                std::swap(items[i], items[other]);
                i = other;
            }
            refresh(focus);
        };
        if (id == move_up || id == move_down || id == remove_entry) {
            if (goals) reorder(doc.objectives, pos.objective, records);
            else if (squads) reorder(doc.squads, pos.squad, records);
            else if (routes) reorder(doc.routes, pos.route, records);
            else reorder(doc.triggers, pos.trigger, records);
        } else if (squads && valid(doc.squads, pos.squad)) {
            reorder(doc.squads[pos.squad].members, pos.member, members);
        } else if (routes && valid(doc.routes, pos.route)) {
            reorder(doc.routes[pos.route].points, pos.point, waypoints);
        } else if (valid(doc.triggers, pos.trigger)) {
            auto& t = doc.triggers[pos.trigger];
            if (id == delete_condition) reorder(t.conditions, pos.condition, conditions);
            else reorder(t.actions, pos.action, action_list);
        }
    }
    void commit(bool apply) {
        if (properties()) { warn(L"Finish the current row or return to the trigger first."); return; }
        auto draft = project;
        draft.mission = doc;
        std::string error;
        if (!stabilize_actor_ids(draft, error) || !validate_mission_document(draft, error)) {
            warn(wide(error));
            return;
        }
        if (!apply) {
            check_routes();
            if (!route_gaps.empty()) {
                const auto gap = route_gaps.front();
                const int index = by_id(doc.routes, gap.route);
                if (index >= 0) {
                    page = Page::routes;
                    pos.route = index;
                    pos.point = int(gap.to);
                    choose_tool(Tool::pick);
                    view.fit_map(map, project, camera);
                    refresh(waypoints);
                    warn(wide(doc.routes[index].name) + L"   /   " + gap_message(gap));
                    return;
                }
            }
            bool outcome = false;
            for (const auto& t : doc.triggers) for (const auto& a : t.actions)
                outcome |= a.kind == Action::victory || a.kind == Action::defeat;
            if (!outcome) warn(L"References are valid. No trigger declares victory or defeat yet.");
            else notify(L"Mission references and fields are valid. Playtest in Studio to check the outcome.");
            return;
        }
        output = doc;
        EndDialog(w, IDOK);
    }
    void cancel() {
        if (properties()) { finish_property(false); return; }
        if (!changed || output.value_or(MissionDocument{}) == doc ||
            confirm(L"Discard the uncommitted changes to this mission?")) EndDialog(w, IDCANCEL);
    }
    void command(int id, int code) {
        if (syncing) return;
        if (code == EN_CHANGE) { edit_text(id); return; }
        if (code == EN_KILLFOCUS) { editing = 0; return; }
        if (id == records && code == LBN_SELCHANGE) {
            const int i = row(records);
            if (i < 0) return;
            entry_index() = i;
            if (page == Page::triggers) pos.condition = pos.action = 0;
            if (page == Page::squads) pos.member = 0;
            if (page == Page::routes) { pos.point = 0; choose_tool(Tool::waypoint); }
            refresh(records);
            return;
        }
        if (id == waypoints && valid(doc.routes, pos.route)) {
            if (code == LBN_SELCHANGE || code == LBN_DBLCLK) {
                pos.point = row(waypoints);
                point_buttons();
                auto& points = doc.routes[pos.route].points;
                if (code == LBN_DBLCLK && valid(points, pos.point)) focus_on(points[pos.point]);
                redraw();
            }
            return;
        }
        if (id == members && valid(doc.squads, pos.squad)) {
            if (code == LBN_SELCHANGE || code == LBN_DBLCLK) {
                pos.member = row(members);
                const auto& ids = doc.squads[pos.squad].members;
                if (!valid(ids, pos.member)) return;
                const int i = by_id(objects, ids[pos.member]);
                pick_target(i);
                if (code == LBN_DBLCLK && i >= 0) focus_on(objects[i].cell);
            }
            return;
        }
        if ((id == conditions || id == action_list) && valid(doc.triggers, pos.trigger)) {
            if (code == LBN_SELCHANGE || code == LBN_DBLCLK) {
                if (id == conditions) pos.condition = row(conditions);
                else {
                    pos.action = row(action_list);
                    enabled(prior_action, pos.action > 0);
                    enabled(next_action, pos.action >= 0 && pos.action+1 < int(doc.triggers[pos.trigger].actions.size()));
                }
                if (code == LBN_DBLCLK) open_property(id == conditions ? Page::condition : Page::action);
            }
            return;
        }
        if (code == CBN_SELCHANGE) {
            if (id == type_box) parameters();
            else if (id == parameter_box) show_reference();
            else if (id == argument_box) { pos.route = choice(id); redraw(); }
            else if (id == region_list) pick_region(choice(region_list));
            else if (id == target_list) pick_target(choice(target_list));
            else if (id == loop_route && valid(doc.routes, pos.route)) {
                checkpoint();
                doc.routes[pos.route].loop = choice(id) == 1;
                refresh(loop_route);
            }
            else if ((id == requirement || id == visibility) && valid(doc.objectives, pos.objective)) {
                checkpoint();
                auto& o = doc.objectives[pos.objective];
                (id == requirement ? o.required : o.initially_visible) = choice(id) == 0;
                replace_row(records, pos.objective, record(pos.objective));
            }
            return;
        }
        if (code != BN_CLICKED) return;
        switch (id) {
        case undo: case redo: travel(id == undo); break;
        case verify: case accept: commit(id == accept); break;
        case clear_mission:
            if (confirm(L"Remove this visual mission and return to the map's built-in mission settings?")) {
                output.reset(); EndDialog(w, IDOK);
            }
            break;
        case IDCANCEL: cancel(); break;
        case IDOK:
            if (properties() && IsWindowEnabled(child(apply_property))) finish_property(true);
            break;
        case tab_objectives: case tab_triggers: case tab_squads: case tab_routes:
            page = id == tab_objectives ? Page::objectives : id == tab_squads ? Page::squads :
                   id == tab_routes ? Page::routes : Page::triggers;
            if (page == Page::routes && !doc.routes.empty()) choose_tool(Tool::waypoint);
            else if (page == Page::squads || tool == Tool::waypoint) choose_tool(Tool::pick);
            refresh(id);
            notify(page == Page::objectives ? L"Choose which objectives are required and what the player sees at the start." :
                page == Page::squads ? L"Group mobile units by selecting them on the map or choosing them from Units / waves." :
                page == Page::routes ? L"Add a route, then click dry cells in order. Use Assign route in a trigger to activate it." :
                L"Triggers run once, in list order. Select WHEN to change the event and hold time.");
            break;
        case add_entry: case duplicate: case remove_entry: case move_up: case move_down:
        case remove_member: case previous_point: case next_point: case remove_point:
        case delete_condition: case delete_action: case prior_action: case next_action:
            entry_command(id); break;
        case add_member: append_member(); break;
        case place_waypoint:
            choose_tool(Tool::waypoint);
            notify(L"Click dry cells on the map to extend the selected route.");
            break;
        case find_point:
            if (valid(doc.routes, pos.route) && valid(doc.routes[pos.route].points, pos.point)) {
                choose_tool(Tool::waypoint);
                focus_on(doc.routes[pos.route].points[pos.point]);
            }
            break;
        case pick_object:
            choose_tool(Tool::pick);
            notify(L"Click a unit or choose a placement or wave from the list below the map.");
            break;
        case draw_region:
            choose_tool(Tool::region);
            notify(pos.region < 0 ? L"Drag on the map to create your first region." :
                L"Drag to redraw the selected region. Choose + Region first to make another.");
            break;
        case fit_view: view.fit_map(map, project, camera); redraw(); break;
        case add_region: {
            Cell c = hover.value_or(Cell{project.width / 2, project.height / 2});
            create_region(c, c); break;
        }
        case remove_region: erase_region(); break;
        case locate_region:
            if (valid(doc.regions, pos.region)) {
                const auto& r = doc.regions[pos.region];
                choose_tool(Tool::region);
                focus_on({(r.from.x+r.to.x)/2, (r.from.y+r.to.y)/2});
            }
            break;
        case locate_object:
            if (valid(objects, pos.object)) {
                pick_target(pos.object);
                focus_on(objects[pos.object].cell);
            }
            break;
        case event_button: open_property(Page::event); break;
        case add_condition: case edit_condition: open_property(Page::condition, id==add_condition); break;
        case add_action: case edit_action: open_property(Page::action, id==add_action); break;
        case apply_property: case back: finish_property(id == apply_property); break;
        default: break;
        }
    }
};

INT_PTR CALLBACK dialog_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    auto* e = reinterpret_cast<Editor*>(GetWindowLongPtrW(w, DWLP_USER));
    try {
        if (msg == WM_INITDIALOG) {
            e = reinterpret_cast<Editor*>(lp);
            SetWindowLongPtrW(w, DWLP_USER, lp);
            e->w = w;
            e->setup();
            SetFocus(e->child(e->doc.objectives.empty() ? add_entry : records));
            return FALSE;
        }
        if (!e) return FALSE;
        switch (msg) {
        case WM_MEASUREITEM:
            reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->itemHeight = 24;
            return TRUE;
        case WM_DRAWITEM: {
            const auto& d = *reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
            if (d.CtlType == ODT_BUTTON) e->paint_button(d);
            else if (d.CtlType == ODT_COMBOBOX || d.CtlType == ODT_LISTBOX) e->paint_option(d);
            else return FALSE;
            return TRUE;
        }
        case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: {
            auto dc = reinterpret_cast<HDC>(wp);
            bool caption = msg == WM_CTLCOLORSTATIC;
            SetTextColor(dc, caption ? muted : ink);
            SetBkColor(dc, caption ? section : field);
            return reinterpret_cast<INT_PTR>(caption ? e->fonts.section_brush : e->fonts.field_brush);
        }
        case WM_ERASEBKGND: return TRUE;
        case WM_PAINT: e->paint(); return TRUE;
        case WM_COMMAND: e->command(LOWORD(wp), HIWORD(wp)); return TRUE;
        case WM_CLOSE: e->cancel(); return TRUE;
        case WM_MOUSEMOVE: case WM_MOUSEWHEEL: case WM_MBUTTONDOWN: case WM_MBUTTONUP:
        case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_CAPTURECHANGED:
        case WM_CANCELMODE: case WM_RBUTTONDOWN:
            return e->mouse(msg, wp, lp) ? TRUE : FALSE;
        default: break;
        }
    } catch (const std::exception& error) {
        MessageBoxW(w, wide(error.what()).c_str(), L"Mission designer", MB_OK | MB_ICONERROR);
        EndDialog(w, IDCANCEL);
        return TRUE;
    }
    return FALSE;
}
} // namespace

bool edit_visual_mission(HWND owner, const Project& project, std::optional<MissionDocument>& output,
                         const SceneLook* look, const SpriteBank* sprites) {
    struct alignas(DWORD) Template {
        DLGTEMPLATE dialog{};
        WORD menu{}, cls{}, title{};
    } skin;
    skin.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | WS_CLIPCHILDREN;
    skin.dialog.cx = 490;
    skin.dialog.cy = 300;
    Editor state(project, output, look, sprites);
    const auto result = DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &skin.dialog, owner, dialog_proc,
                                                 reinterpret_cast<LPARAM>(&state));
    if (result == -1) MessageBoxW(owner, L"Could not open the mission designer.", L"Switchyard Studio", MB_ICONERROR);
    return result == IDOK;
}
} // namespace sy
