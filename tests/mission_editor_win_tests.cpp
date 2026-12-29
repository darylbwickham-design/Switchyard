// Native controls on a message-only window. No top-level window, desktop input,
// display reads, focus changes, mouse capture or interactive prompts.
#include "mission_editor_win.hpp"
#include "mission_demo.hpp"
#include "content.hpp"

#include <windowsx.h>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
bool accepted{};
bool unexpected_prompt{};
LONG test_width{}, test_height{};
HWND suppress_focus(HWND target) { return target; }
HWND no_capture() { return nullptr; }
BOOL no_release() { return TRUE; }
BOOL record_result(HWND, INT_PTR code) { accepted = code == IDOK; return TRUE; }
int reject_prompt(HWND, const wchar_t*, const wchar_t*, UINT) { unexpected_prompt = true; return IDNO; }
BOOL test_monitor_info(HMONITOR, LPMONITORINFO info) {
    info->rcWork = {0, 0, test_width, test_height};
    return TRUE;
}
} // namespace

// White-box test of the production dialog procedure. Substitute only the
// desktop-facing services. All list, edit, button and combo behavior stays native.
#define SetFocus suppress_focus
#define SetCapture suppress_focus
#define GetCapture no_capture
#define ReleaseCapture no_release
#define EndDialog record_result
#define MessageBoxW reject_prompt
#define MonitorFromWindow(window, flags) nullptr
#define GetMonitorInfoW test_monitor_info
#define edit_visual_mission test_only_visual_mission
#include "mission_editor_win.cpp"
#undef edit_visual_mission
#undef GetMonitorInfoW
#undef MonitorFromWindow
#undef MessageBoxW
#undef EndDialog
#undef ReleaseCapture
#undef GetCapture
#undef SetCapture
#undef SetFocus

namespace {
using namespace sy;
namespace fs = std::filesystem;

void require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

constexpr auto window_class = L"Switchyard.MissionEditor.Tests";
LRESULT CALLBACK host_proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_DRAWITEM: case WM_MEASUREITEM: case WM_COMMAND: case WM_INITDIALOG:
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_MOUSEMOVE:
        return dialog_proc(w, msg, wp, lp);
    default: return DefWindowProcW(w, msg, wp, lp);
    }
}

struct HiddenControls {
    HWND host{CreateWindowExW(0, window_class, L"", WS_CHILD, 0, 0, 0, 0,
                              HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr)};
    Editor editor;

    HiddenControls(const Project& project, std::optional<MissionDocument>& result, const SceneLook& look)
        : editor(project, result, &look, nullptr) {
        require(host && !IsWindowVisible(host), "Could not create a message-only test window.");
        accepted = unexpected_prompt = false;
        SendMessageW(host, WM_INITDIALOG, 0, reinterpret_cast<LPARAM>(&editor));
        require(!unexpected_prompt && !IsWindowVisible(host), "Editor initialization failed.");
    }
    ~HiddenControls() {
        SetWindowLongPtrW(host, DWLP_USER, 0);
        DestroyWindow(host);
    }
    HiddenControls(const HiddenControls&) = delete;
    HiddenControls& operator=(const HiddenControls&) = delete;
    HWND widget(int id) const {
        auto c = GetDlgItem(host, id);
        require(c && IsWindowEnabled(c) && (GetWindowLongPtrW(c, GWL_STYLE) & WS_VISIBLE),
                "Expected enabled control " + std::to_string(id) + ".");
        return c;
    }
    void click(int id) const {
        SendMessageW(widget(id), BM_CLICK, 0, 0);
        require(!unexpected_prompt, "Unexpected prompt while using button " + std::to_string(id));
    }
    void type(int id, const std::string& value) const {
        auto c = widget(id);
        const auto input = Editor::multiline(value);
        SendMessageW(c, EM_SETSEL, 0, -1);
        SendMessageW(c, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(input.c_str()));
        require(text(c) == input, "Text edit mismatch in control " + std::to_string(id));
    }
    void choose(int id, int index, bool list = false) const {
        const auto c = widget(id);
        auto selected = SendMessageW(c, list ? LB_SETCURSEL : CB_SETCURSEL, index, 0);
        require(selected == index && index >= 0, "Selection failed in control " + std::to_string(id));
        SendMessageW(host, WM_COMMAND, MAKEWPARAM(id, list ? LBN_SELCHANGE : CBN_SELCHANGE),
                     reinterpret_cast<LPARAM>(c));
    }
    void layout() const {
        for (auto c : editor.details) {
            if (!(GetWindowLongPtrW(c, GWL_STYLE) & WS_VISIBLE)) continue;
            RECT r{};
            GetWindowRect(c, &r);
            MapWindowPoints(nullptr, host, reinterpret_cast<POINT*>(&r), 2);
            require(r.top >= 0 && r.left >= 0 && r.right <= editor.width && r.bottom <= editor.h - 46,
                    "Clipped property control " + std::to_string(GetDlgCtrlID(c)));
        }
    }
    LPARAM point_at(Cell cell) const {
        const auto map = editor.map;
        for (LONG y = map.top; y < map.bottom; ++y)
            for (LONG x = map.left; x < map.right; ++x)
                if (editor.view.pick(map, editor.project, editor.camera, {x, y}) == cell)
                    return MAKELPARAM(x, y);
        throw std::runtime_error("Could not pick the requested map cell.");
    }
    void region(const MissionRegion& value) const {
        click(add_region);
        type(region_name, value.name);
        // Deliberately drag in reverse to exercise inclusive normalization.
        auto from = point_at(value.to), to = point_at(value.from);
        SendMessageW(host, WM_LBUTTONDOWN, MK_LBUTTON, from);
        SendMessageW(host, WM_MOUSEMOVE, MK_LBUTTON, to);
        SendMessageW(host, WM_LBUTTONUP, 0, to);
        require(editor.doc.regions.back() == value, "Region authoring failed for " + value.name);
    }
    void squad(const MissionSquad& value) const {
        click(add_entry);
        type(name_field, value.name);
        for (auto id : value.members) {
            choose(target_list, by_id(editor.objects, id));
            click(add_member);
        }
        click(add_member);
        require(editor.doc.squads.back() == value, "Duplicate squad member was not blocked.");
        choose(target_list, by_id(editor.objects, 4)); // Static shed.
        click(add_member);
        require(editor.doc.squads.back() == value, "A nonmobile actor joined the squad.");
        click(remove_member);
        choose(target_list, by_id(editor.objects, value.members.back()));
        click(add_member);
        require(editor.doc.squads.back() == value, "Squad authoring failed for " + value.name);
        layout();
    }
    void waypoint(Cell c) const {
        const auto position = point_at(c);
        SendMessageW(host, WM_LBUTTONDOWN, MK_LBUTTON, position);
        SendMessageW(host, WM_LBUTTONUP, 0, position);
    }
    void route(const MissionRoute& value) const {
        click(add_entry);
        type(name_field, value.name);
        choose(loop_route, value.loop ? 1 : 0);
        click(place_waypoint);
        waypoint({17, 8}); // River, outside the bridge.
        require(editor.doc.routes.back().points.empty(), "Water waypoint was not blocked.");
        for (auto c : value.points) waypoint(c);
        require(editor.doc.routes.back() == value, "Route authoring failed for " + value.name);
        click(previous_point);
        require(editor.doc.routes.back() != value, "Moving a waypoint had no effect.");
        click(next_point);
        click(remove_point);
        waypoint(value.points.back());
        require(editor.doc.routes.back() == value, "Editing waypoints changed the route.");
        layout();
    }
    void target(U32 id) const {
        if (!id) return;
        const auto& ids = editor.parameter_ids;
        const auto it = std::find(ids.begin(), ids.end(), id);
        require(it != ids.end(), "Expected target ID was missing from the native picker.");
        choose(parameter_box, int(it - ids.begin()));
    }
    void check_row(const MissionCheck& c, bool event, int hold = 0) const {
        click(event ? event_button : add_condition);
        choose(type_box, int(c.kind));
        if (event) type(hold_time, utf8(seconds(hold)));
        if (c.kind == Check::time_reached) type(time_field, utf8(seconds(c.ticks)));
        target(c.target);
        layout();
        click(apply_property);
    }
    void action(const MissionAction& a) const {
        click(add_action);
        choose(type_box, int(a.kind));
        if (a.kind == Action::message) type(body, a.text);
        target(a.target);
        if (a.kind == Action::assign_route) choose(argument_box, by_id(editor.doc.routes, a.argument));
        layout();
        click(apply_property);
    }
    void trigger(const MissionTrigger& t) const {
        click(add_entry);
        type(name_field, t.name);
        check_row(t.event, true, t.hold_ticks);
        for (const auto& c : t.conditions) check_row(c, false);
        for (const auto& a : t.actions) action(a);
        require(editor.doc.triggers.back() == t, "Trigger authoring failed for " + t.name);
        layout();
    }
    void apply() const {
        click(verify);
        require(!editor.problem, utf8(editor.feedback));
        click(accept);
        require(accepted && !unexpected_prompt, "Apply mission rejected the document.");
    }
};

Project authored_mission(LONG width, LONG height, bool escort) {
    test_width = width;
    test_height = height;
    auto source = escort ? make_canyon_escort() : make_relay_crossing();
    auto& project = source.project;
    const auto expected = *project.mission;
    project.mission.reset();
    std::optional<MissionDocument> result;
    {
        // The map, actors and waiting wave are inputs. Every mission element
        // below has to go through a native control or the actual map picker.
        HiddenControls ui(project, result, source.look);
        ui.layout();
        ui.type(intro, expected.briefing);
        for (const auto& r : expected.regions) ui.region(r);
        for (const auto& o : expected.objectives) {
            ui.click(add_entry);
            ui.type(name_field, o.title);
            ui.type(description, o.description);
            ui.choose(requirement, o.required ? 0 : 1);
            ui.choose(visibility, o.initially_visible ? 0 : 1);
            ui.layout();
        }
        if (escort) {
            ui.click(tab_squads);
            for (const auto& s : expected.squads) ui.squad(s);
            ui.click(tab_routes);
            for (const auto& r : expected.routes) ui.route(r);
        }
        ui.click(tab_triggers);
        for (const auto& t : expected.triggers) ui.trigger(t);
        ui.click(remove_region);
        require(ui.editor.doc.regions.size() == expected.regions.size(), "Deleted a referenced region.");
        ui.click(prior_action);
        require(ui.editor.doc != expected, "Action reorder had no effect.");
        ui.click(undo);
        require(ui.editor.doc == expected, "Undo did not restore authored mission.");
        ui.click(redo);
        ui.click(next_action);
        if (escort) {
            ui.check_row({Check::squad_route_complete, 1}, false);
            require(ui.editor.doc.triggers.back().conditions.back() == MissionCheck{Check::squad_route_complete, 1},
                    "Squad route condition was not authored.");
            ui.click(delete_condition);
            for (auto tab : {tab_squads, tab_routes}) {
                ui.click(tab);
                ui.click(remove_entry);
                require(ui.editor.problem && ui.editor.doc == expected, "Deleted a referenced squad or route.");
            }
        }
        ui.apply();
    }
    require(result && *result == expected, "Reconstructed mission differs from the source.");
    project.mission = result;
    if (escort) {
        // Cut the land between points 2 and 3 on a separate terrain copy.
        // The warning should inspect that leg without rewriting the mission.
        auto isolated = project;
        for (int y = 0; y < isolated.height; ++y)
            isolated.terrain[isolated.index({19, y})].tile = Tile::water;
        auto draft = isolated.mission;
        HiddenControls ui(isolated, draft, source.look);
        ui.click(verify);
        require(ui.editor.problem && ui.editor.page == Page::routes &&
                ui.editor.pos.route == 0 && ui.editor.pos.point == 2 &&
                ui.editor.feedback.find(L"East station route") != std::wstring::npos &&
                ui.editor.feedback.find(L"waypoints 2 and 3") != std::wstring::npos,
                "Check did not identify the disconnected route segment.");
        ui.click(accept);
        require(accepted && draft == isolated.mission, "A terrain warning blocked Apply or changed the mission.");
    }
    if (!escort) {
        HiddenControls ui(project, result, source.look);
        ui.type(intro, "The river crossing is sealed.\nHold the west relay pad to open a route to the east landing site.");
        ui.type(name_field, "Bring the west relay online");
        ui.type(description, "Hold the west station's concrete pad for two seconds to release the crossing.");
        ui.region({4, "East causeway", {19, 10}, {22, 12}});
        ui.click(tab_triggers);
        ui.choose(records, 0, true);
        ui.choose(action_list, 1, true);
        ui.click(edit_action);
        ui.type(body, "Bridge locked. Keep a mobile unit on the west relay pad for two seconds.");
        ui.click(apply_property);
        ui.trigger({6, "East bank reached", {Check::allies_in_region, 4}, 0,
                    {{Check::objective_complete, 1}},
                    {{Action::message, 0, "East bank reached. Continue to the landing pad."}}});
        ui.apply();
    }
    if (!escort) require(result->objectives[0].title == "Bring the west relay online" &&
            result->briefing.find('\n') != std::string::npos &&
            result->triggers.front().actions[1].text.starts_with("Bridge locked.") &&
            result->regions.size() == 4 && result->triggers.size() == 6, "Missing edits after Apply.");
    project.mission = std::move(result);
    std::string error;
    if (!stabilize_actor_ids(project, error) || !validate(project, error)) throw std::runtime_error(error);
    return project;
}
} // namespace

int wmain(int argc, wchar_t** argv) try {
    const bool escort = argc > 1 && std::wstring_view(argv[1]) == L"--route";
    const int file_index = escort ? 2 : 1;
    if (argc > file_index + 1)
        throw std::runtime_error("Usage: mission_editor_win_tests.exe [--route] [new-file.syd]");
    WNDCLASSW wc{};
    wc.lpfnWndProc = host_proc;
    wc.cbWndExtra = DLGWINDOWEXTRA;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = window_class;
    require(RegisterClassW(&wc) != 0, "Could not register hidden test host.");
    auto project = authored_mission(1344, 820, escort);
    require(project == authored_mission(990, 660, escort), "The compact layout changed the resulting mission.");
    if (argc > file_index) {
        const fs::path path(argv[file_index]);
        require(path.extension() == L".syd" && !fs::exists(path), "Provide a new .syd file path.");
        std::string error;
        Project loaded;
        if (!save_project(project, path, error) || !load_project(path, loaded, error))
            throw std::runtime_error(error);
        require(loaded == project, "Saved mission did not round-trip.");
        std::cout << "Saved and reloaded the editor-authored project.\n";
    }
    std::cout << "Native mission controls PASS at both sizes. ";
    if (escort) std::cout << "Rebuilt Canyon Escort from an empty mission, including 2 squads and 2 routes.\n";
    else std::cout << "Rebuilt Relay Crossing from an empty mission, "
                      "then edited and applied 4 regions, 3 objectives and 6 triggers.\n";
    return 0;
} catch (const std::exception& problem) {
    std::cerr << "Mission editor test failed: " << problem.what() << '\n';
    return 1;
}
