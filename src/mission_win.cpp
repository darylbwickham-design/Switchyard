#include "mission_win.hpp"

#include "content.hpp"
#include "map_edit.hpp"
#include "sample.hpp"

#include <algorithm>
#include <array>
#include <cwchar>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>

namespace sy {
namespace {

enum Field {
    game_title = 100, deadline, charge, transfer, flood, drain, feeds, waves,
    wave_time, wave_x, wave_y, wave_kind, add_wave, remove_wave, map_width, map_height,
    objective, objective_help, deadline_label, trigger_only, update_wave
};

struct MissionEditor {
    Project& draft;
    HFONT font{};
    std::size_t actor{};
    bool creating{};
};

std::wstring widen(std::string_view text) {
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring result(static_cast<std::size_t>(length), L'\0');
    if (length) MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), length);
    return result;
}

std::string narrow(std::wstring_view text) {
    const int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                                           nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(length), '\0');
    if (length) WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                                    result.data(), length, nullptr, nullptr);
    return result;
}

HWND widget(HWND window, int id, const wchar_t* cls, const wchar_t* text, int x, int y, int w, int h,
            DWORD style = 0, DWORD ex = 0) {
    auto* editor = reinterpret_cast<MissionEditor*>(GetWindowLongPtrW(window, DWLP_USER));
    HWND widget = CreateWindowExW(ex, cls, text, WS_CHILD | WS_VISIBLE | style,
        x, y, w, h, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
    SendMessageW(widget, WM_SETFONT, reinterpret_cast<WPARAM>(editor->font), TRUE);
    return widget;
}

void send_label(HWND window, const wchar_t* text, int x, int y, int width) {
    widget(window, 0, L"STATIC", text, x, y, width, 22);
}

void input(HWND window, int id, const std::wstring& text, int x, int y, int width, bool numeric = true) {
    auto edit = widget(window, id, L"EDIT", text.c_str(), x, y, width, 25,
                       WS_TABSTOP | ES_AUTOHSCROLL | (numeric ? ES_NUMBER : 0), WS_EX_CLIENTEDGE);
    SendMessageW(edit, EM_SETLIMITTEXT, numeric ? 5 : 128, 0);
}

void add_items(HWND combo, UINT command, std::initializer_list<const wchar_t*> values) {
    for (auto* value : values)
        SendMessageW(combo, command, 0, reinterpret_cast<LPARAM>(value));
}

std::wstring get_text(HWND window, int id) {
    wchar_t field[256]{};
    GetDlgItemTextW(window, id, field, static_cast<int>(std::size(field)));
    return field;
}

std::optional<int> get_number(HWND window, int id, int minimum, int maximum) {
    const auto value = get_text(window, id);
    wchar_t* tail{};
    const auto number = std::wcstol(value.c_str(), &tail, 10);
    if (tail == value.c_str() || *tail || number < minimum || number > maximum) return {};
    return static_cast<int>(number);
}

std::wstring wave_text(const Wave& wave, std::uint32_t id) {
    const int seconds = wave.at_tick / ticks_per_second;
    wchar_t text[96]{};
    const auto* kind = wave.kind == Actor::raider ? L"Vehicle" : L"Walker";
    if (wave.at_tick < 0) swprintf_s(text, L"#%u   Trigger   %ls   (%d, %d)", id, kind, wave.entry.x, wave.entry.y);
    else swprintf_s(text, L"#%u   %02d:%02d     %ls   (%d, %d)", id, seconds / 60, seconds % 60, kind, wave.entry.x, wave.entry.y);
    return text;
}

void fill_waves(HWND window, const Project& project) {
    auto list = GetDlgItem(window, waves);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    for (std::size_t i = 0; i < project.waves.size(); ++i)
        SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wave_text(project.waves[i], wave_id(project, i)).c_str()));
}

void sync_wave_fields(HWND window, const Project& project, bool fill) {
    const auto row = SendDlgItemMessageW(window, waves, LB_GETCURSEL, 0, 0);
    const bool selected = row >= 0 && static_cast<std::size_t>(row) < project.waves.size();
    EnableWindow(GetDlgItem(window, update_wave), selected);
    EnableWindow(GetDlgItem(window, remove_wave), selected);
    if (selected && fill) {
        const auto& wave = project.waves[static_cast<std::size_t>(row)];
        SetDlgItemInt(window, wave_time, static_cast<UINT>(std::max(0, wave.at_tick) / ticks_per_second), FALSE);
        SetDlgItemInt(window, wave_x, static_cast<UINT>(wave.entry.x), FALSE);
        SetDlgItemInt(window, wave_y, static_cast<UINT>(wave.entry.y), FALSE);
        SendDlgItemMessageW(window, wave_kind, CB_SETCURSEL, wave.kind == Actor::enemy_walker ? 1 : 0, 0);
        CheckDlgButton(window, trigger_only, wave.at_tick < 0 ? BST_CHECKED : BST_UNCHECKED);
    }
    EnableWindow(GetDlgItem(window, wave_time), IsDlgButtonChecked(window, trigger_only) != BST_CHECKED);
}

void size_dialog(HWND window, int client_width, int client_height) {
    RECT bounds{0, 0, client_width, client_height};
    AdjustWindowRect(&bounds, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE);
    RECT owner{};
    GetWindowRect(GetParent(window), &owner);
    const int width = bounds.right - bounds.left;
    const int height = bounds.bottom - bounds.top;
    SetWindowPos(window, nullptr, owner.left + (owner.right - owner.left - width) / 2,
                 owner.top + (owner.bottom - owner.top - height) / 2, width, height, SWP_NOZORDER);
}

ObjectiveMode selected_objective(HWND window) {
    const auto choice = SendDlgItemMessageW(window, objective, CB_GETCURSEL, 0, 0);
    if (choice == 1) return ObjectiveMode::elimination;
    if (choice == 2) return ObjectiveMode::survival;
    return ObjectiveMode::evacuation;
}

void update_objective_fields(HWND window) {
    const auto mode = selected_objective(window);
    const bool evacuation = mode == ObjectiveMode::evacuation;
    for (const int field : {charge, transfer, flood, drain, feeds})
        EnableWindow(GetDlgItem(window, field), evacuation);
    SetDlgItemTextW(window, deadline_label, mode == ObjectiveMode::survival ? L"Survive for" : L"Time limit");
    SetDlgItemTextW(window, objective_help, evacuation ? L"Charge the train and depart before time expires." :
        mode == ObjectiveMode::elimination ? L"Clear all hostiles and scheduled waves before time expires." :
                                            L"Keep at least one mobile allied unit alive until time expires.");
}

void initialize(HWND window, MissionEditor& editor) {
    SetWindowTextW(window, L"Mission settings");
    editor.font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    size_dialog(window, 596, 449);

    send_label(window, L"Game title", 18, 21, 110);
    input(window, game_title, widen(editor.draft.title), 18, 44, 255, false);
    send_label(window, L"Win condition", 18, 81, 110);
    const auto mode = widget(window, objective, L"COMBOBOX", L"", 130, 77, 143, 110, WS_TABSTOP | CBS_DROPDOWNLIST);
    add_items(mode, CB_ADDSTRING, {L"Evacuation", L"Elimination", L"Survival"});
    SendMessageW(mode, CB_SETCURSEL, static_cast<WPARAM>(editor.draft.objective), 0);
    const std::array times{
        std::pair{deadline, L"Time limit"},
        std::pair{charge, L"Required charge"},
        std::pair{transfer, L"Power transfer"},
        std::pair{flood, L"Flood delay"},
        std::pair{drain, L"Drain delay"}
    };
    const std::array ticks{editor.draft.deadline_ticks, editor.draft.charge_ticks, editor.draft.transfer_ticks,
                           editor.draft.flood_ticks, editor.draft.drain_ticks};
    for (std::size_t row = 0; row < times.size(); ++row) {
        const int y = 115 + static_cast<int>(row) * 31;
        widget(window, row == 0 ? deadline_label : 0, L"STATIC", times[row].second, 18, y + 3, 138, 22);
        input(window, times[row].first, std::to_wstring(std::max(1, ticks[row] / ticks_per_second)), 160, y, 80);
        send_label(window, L"sec", 244, y + 3, 27);
    }
    send_label(window, L"Initial circuits", 18, 272, 135);
    auto combo = widget(window, feeds, L"COMBOBOX", L"", 18, 294, 255, 120, WS_TABSTOP | CBS_DROPDOWNLIST);
    add_items(combo, CB_ADDSTRING, {L"Gantry + Pumps", L"Gantry + Sentry", L"Pumps + Sentry"});
    SendMessageW(combo, CB_SETCURSEL, editor.draft.initial_feeds == charge_and_pump ? 0 :
                                    editor.draft.initial_feeds == charge_and_sentry ? 1 : 2, 0);
    send_label(window, L"Map width", 18, 334, 73);
    input(window, map_width, std::to_wstring(editor.draft.width), 96, 330, 50);
    send_label(window, L"Map height", 18, 365, 73);
    input(window, map_height, std::to_wstring(editor.draft.height), 96, 361, 50);

    send_label(window, L"Incoming waves", 301, 21, 252);
    widget(window, waves, L"LISTBOX", L"", 301, 44, 276, 189, WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY, WS_EX_CLIENTEDGE);
    fill_waves(window, editor.draft);
    send_label(window, L"Time (sec)", 301, 239, 77);
    input(window, wave_time, L"60", 301, 261, 75);
    send_label(window, L"Cell X", 389, 239, 70);
    input(window, wave_x, L"2", 389, 261, 58);
    send_label(window, L"Cell Y", 454, 239, 70);
    input(window, wave_y, L"2", 454, 261, 58);
    auto kind = widget(window, wave_kind, L"COMBOBOX", L"", 301, 295, 154, 100, WS_TABSTOP | CBS_DROPDOWNLIST);
    add_items(kind, CB_ADDSTRING, {L"Hostile vehicle", L"Hostile walker"});
    SendMessageW(kind, CB_SETCURSEL, 0, 0);
    widget(window, add_wave, L"BUTTON", L"Add wave", 463, 295, 114, 27, WS_TABSTOP | BS_PUSHBUTTON);
    widget(window, trigger_only, L"BUTTON", L"Trigger only", 301, 332, 154, 27, WS_TABSTOP | BS_AUTOCHECKBOX);
    widget(window, update_wave, L"BUTTON", L"Update wave", 463, 333, 114, 27, WS_TABSTOP | BS_PUSHBUTTON);
    widget(window, remove_wave, L"BUTTON", L"Remove selected wave", 301, 368, 276, 27, WS_TABSTOP | BS_PUSHBUTTON);
    widget(window, objective_help, L"STATIC", L"", 18, 409, 373, 36);
    widget(window, IDOK, L"BUTTON", L"Apply", 401, 408, 82, 28, WS_TABSTOP | BS_DEFPUSHBUTTON);
    widget(window, IDCANCEL, L"BUTTON", L"Cancel", 495, 408, 82, 28, WS_TABSTOP | BS_PUSHBUTTON);
    update_objective_fields(window);
    sync_wave_fields(window, editor.draft, false);
}

void report(HWND window, const wchar_t* message) {
    MessageBoxW(window, message, L"Mission settings", MB_OK | MB_ICONWARNING);
}

bool apply(HWND window, Project& draft) {
    Project next = draft;
    next.title = narrow(get_text(window, game_title));
    next.objective = selected_objective(window);
    for (const auto [id, output] : std::initializer_list<std::pair<int, int*>>{
             {deadline, &next.deadline_ticks}, {charge, &next.charge_ticks}, {transfer, &next.transfer_ticks},
             {flood, &next.flood_ticks}, {drain, &next.drain_ticks}}) {
        if (id != deadline && next.objective != ObjectiveMode::evacuation) continue;
        auto value = get_number(window, id, 1, 86400);
        if (!value) { report(window, L"Enter each duration as a whole number from 1 to 86400 seconds."); return false; }
        if (*value != *output / ticks_per_second) *output = *value * ticks_per_second;
    }
    constexpr std::uint8_t options[]{charge_and_pump, charge_and_sentry, pump_and_sentry};
    const auto choice = SendDlgItemMessageW(window, feeds, CB_GETCURSEL, 0, 0);
    if (next.objective == ObjectiveMode::evacuation && choice >= 0 && choice < 3) next.initial_feeds = options[choice];
    const auto width = get_number(window, map_width, 1, max_map_size);
    const auto height = get_number(window, map_height, 1, max_map_size);
    std::string error;
    if (!resize_map(next, {width.value_or(0), height.value_or(0), Tile::dirt}, error) || !validate(next, error)) {
        report(window, widen(error).c_str());
        return false;
    }
    draft = std::move(next);
    return true;
}

enum ResizeField { size_preset = 300, new_terrain, size_note };
constexpr std::array size_presets{Cell{32, 24}, Cell{64, 48}, Cell{96, 64}, Cell{128, 128},
                                  Cell{192, 96}, Cell{max_map_size, max_map_size}};
constexpr std::array fill_tiles{Tile::grass, Tile::dirt, Tile::water, Tile::concrete};

MapResize resize_fields(HWND window) {
    const auto width = get_number(window, map_width, 1, max_map_size).value_or(0);
    const auto height = get_number(window, map_height, 1, max_map_size).value_or(0);
    const auto selected = SendDlgItemMessageW(window, new_terrain, CB_GETCURSEL, 0, 0);
    const auto fill = selected >= 0 && selected < int(fill_tiles.size()) ? fill_tiles[static_cast<std::size_t>(selected)] : Tile::grass;
    return {width, height, fill};
}

void update_resize_preview(HWND window, const MissionEditor& editor) {
    const auto bounds = resize_fields(window);
    const bool valid = valid_map_dimensions(bounds.width, bounds.height);
    const auto preset = std::ranges::find(size_presets, Cell{bounds.width, bounds.height});
    SendDlgItemMessageW(window, size_preset, CB_SETCURSEL,
                        preset == size_presets.end() ? 0 : 1 + (preset - size_presets.begin()), 0);
    std::wstring message;
    bool can_resize = valid;
    if (!valid) {
        message = L"Enter 1 to " + std::to_wstring(max_map_size) + L" cells on each axis.";
    } else {
        message = std::to_wstring(bounds.width * bounds.height) + L" cells";
        if (!editor.creating) {
            const auto impact = inspect_map_resize(editor.draft, bounds);
            message += L"  ·  " + std::to_wstring(impact.added) + L" added  ·  " + std::to_wstring(impact.cropped) + L" cropped";
            can_resize = !impact.placements_outside && !impact.waves_outside && !impact.regions_outside && !impact.markers_outside;
            if (impact.markers_outside)
                message += L"\nMove waypoints, skirmish starts or deposits inside the new bounds first.";
            else if (!can_resize)
                message += L"\nOutside the new bounds: " + std::to_wstring(impact.placements_outside) + L" placements, " +
                           std::to_wstring(impact.waves_outside) + L" waves, " + std::to_wstring(impact.regions_outside) + L" mission regions.";
        }
    }
    SetDlgItemTextW(window, size_note, message.c_str());
    EnableWindow(GetDlgItem(window, IDOK), can_resize);
}

void initialize_resize(HWND window, MissionEditor& editor) {
    editor.font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    SetWindowTextW(window, editor.creating ? L"New blank map" : L"Resize map");
    size_dialog(window, 388, 263);
    send_label(window, L"Map size", 18, 21, 130);
    const auto presets = widget(window, size_preset, L"COMBOBOX", L"", 155, 17, 215, 187, WS_TABSTOP | CBS_DROPDOWNLIST);
    add_items(presets, CB_ADDSTRING, {L"Custom size"});
    for (const auto size : size_presets) {
        const auto label = std::to_wstring(size.x) + L" × " + std::to_wstring(size.y);
        SendMessageW(presets, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
    }
    send_label(window, L"Width", 18, 59, 54);
    input(window, map_width, std::to_wstring(editor.draft.width), 77, 55, 63);
    send_label(window, L"Height", 155, 59, 57);
    input(window, map_height, std::to_wstring(editor.draft.height), 219, 55, 63);
    send_label(window, L"cells", 288, 59, 70);
    send_label(window, editor.creating ? L"Starting terrain" : L"Fill added cells", 18, 96, 130);
    const auto fills = widget(window, new_terrain, L"COMBOBOX", L"", 155, 92, 215, 118, WS_TABSTOP | CBS_DROPDOWNLIST);
    add_items(fills, CB_ADDSTRING, {L"Vegetation", L"Dirt", L"Water", L"Concrete"});
    SendMessageW(fills, CB_SETCURSEL, 0, 0);
    widget(window, size_note, L"STATIC", L"", 18, 133, 352, 42);
    if (!editor.creating)
        send_label(window, L"The origin stays fixed. Resize supports Undo.", 18, 185, 350);
    widget(window, IDOK, L"BUTTON", editor.creating ? L"Create map" : L"Resize map", 175, 219, 103, 28, WS_TABSTOP | BS_DEFPUSHBUTTON);
    widget(window, IDCANCEL, L"BUTTON", L"Cancel", 291, 219, 79, 28, WS_TABSTOP | BS_PUSHBUTTON);
    update_resize_preview(window, editor);
}

INT_PTR CALLBACK resize_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_INITDIALOG) {
        auto* editor = reinterpret_cast<MissionEditor*>(lparam);
        SetWindowLongPtrW(window, DWLP_USER, reinterpret_cast<LONG_PTR>(editor));
        initialize_resize(window, *editor);
        return TRUE;
    }
    if (message != WM_COMMAND) return FALSE;
    auto& editor = *reinterpret_cast<MissionEditor*>(GetWindowLongPtrW(window, DWLP_USER));
    switch (LOWORD(wparam)) {
    case IDCANCEL: EndDialog(window, IDCANCEL); return TRUE;
    case IDOK: {
        const auto bounds = resize_fields(window);
        std::string error;
        if (!resize_map(editor.draft, bounds, error)) {
            MessageBoxW(window, widen(error).c_str(), L"Map size", MB_OK | MB_ICONWARNING);
            return TRUE;
        }
        if (editor.creating) std::ranges::fill(editor.draft.terrain, Terrain{bounds.fill});
        EndDialog(window, IDOK);
        return TRUE;
    }
    case size_preset:
        if (HIWORD(wparam) == CBN_SELCHANGE) {
            const auto choice = SendDlgItemMessageW(window, size_preset, CB_GETCURSEL, 0, 0);
            if (choice > 0 && choice <= int(size_presets.size())) {
                const auto size = size_presets[static_cast<std::size_t>(choice - 1)];
                SetDlgItemInt(window, map_width, size.x, FALSE);
                SetDlgItemInt(window, map_height, size.y, FALSE);
            }
        }
        return TRUE;
    case map_width:
    case map_height:
        if (HIWORD(wparam) == EN_CHANGE) update_resize_preview(window, editor);
        return TRUE;
    default: return FALSE;
    }
}

INT_PTR CALLBACK dialog_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_INITDIALOG) {
        auto* editor = reinterpret_cast<MissionEditor*>(lparam);
        SetWindowLongPtrW(window, DWLP_USER, reinterpret_cast<LONG_PTR>(editor));
        initialize(window, *editor);
        return TRUE;
    }
    if (message != WM_COMMAND) return FALSE;
    auto& draft = reinterpret_cast<MissionEditor*>(GetWindowLongPtrW(window, DWLP_USER))->draft;
    switch (LOWORD(wparam)) {
    case IDOK: if (apply(window, draft)) EndDialog(window, IDOK); return TRUE;
    case IDCANCEL: EndDialog(window, IDCANCEL); return TRUE;
    case objective:
        if (HIWORD(wparam) == CBN_SELCHANGE) update_objective_fields(window);
        return TRUE;
    case waves:
        if (HIWORD(wparam) == LBN_SELCHANGE) sync_wave_fields(window, draft, true);
        return TRUE;
    case trigger_only:
        sync_wave_fields(window, draft, false);
        return TRUE;
    case add_wave:
    case update_wave: {
        const bool dormant = IsDlgButtonChecked(window, trigger_only) == BST_CHECKED;
        const auto time = dormant ? std::optional<int>{0} : get_number(window, wave_time, 0, 86399);
        const auto x = get_number(window, wave_x, 0, draft.width - 1);
        const auto y = get_number(window, wave_y, 0, draft.height - 1);
        if (!time || !x || !y) { report(window, L"Enter a valid time and cell inside the map."); return TRUE; }
        const Cell cell{*x, *y};
        if (draft.terrain[draft.index(cell)].tile == Tile::water) {
            report(window, L"Choose a spawn cell on land.");
            return TRUE;
        }
        const auto kind = SendDlgItemMessageW(window, wave_kind, CB_GETCURSEL, 0, 0) == 1 ? Actor::enemy_walker : Actor::raider;
        const auto row = SendDlgItemMessageW(window, waves, LB_GETCURSEL, 0, 0);
        const bool editing = LOWORD(wparam) == update_wave;
        if (editing && (row < 0 || static_cast<std::size_t>(row) >= draft.waves.size())) return TRUE;
        if (!editing && draft.waves.size() >= 1024) { report(window, L"The map has reached its wave limit."); return TRUE; }
        auto next = draft;
        std::uint32_t id{};
        std::string error;
        if (editing) {
            if (!stabilize_actor_ids(next, error)) { report(window, widen(error).c_str()); return TRUE; }
            auto& wave = next.waves[static_cast<std::size_t>(row)];
            id = wave.id;
            const int tick = dormant ? -1 : wave.at_tick >= 0 && wave.at_tick / ticks_per_second == *time ?
                                         wave.at_tick : *time * ticks_per_second;
            wave = {tick, kind, cell, id};
        } else {
            if (!allocate_actor_id(next, id, error)) { report(window, widen(error).c_str()); return TRUE; }
            next.waves.push_back({dormant ? -1 : *time * ticks_per_second, kind, cell, id});
        }
        if (!validate_mission_document(next, error)) { report(window, widen(error).c_str()); return TRUE; }
        std::stable_sort(next.waves.begin(), next.waves.end(), [](const Wave& a, const Wave& b) {
            if ((a.at_tick < 0) != (b.at_tick < 0)) return a.at_tick >= 0;
            return a.at_tick < b.at_tick;
        });
        draft = std::move(next);
        fill_waves(window, draft);
        const auto item = std::ranges::find(draft.waves, id, &Wave::id);
        SendDlgItemMessageW(window, waves, LB_SETCURSEL, static_cast<WPARAM>(item - draft.waves.begin()), 0);
        sync_wave_fields(window, draft, false);
        return TRUE;
    }
    case remove_wave: {
        const auto index = SendDlgItemMessageW(window, waves, LB_GETCURSEL, 0, 0);
        if (index >= 0 && static_cast<std::size_t>(index) < draft.waves.size()) {
            auto next = draft;
            std::string error;
            if (!stabilize_actor_ids(next, error)) { report(window, widen(error).c_str()); return TRUE; }
            next.waves.erase(next.waves.begin() + index);
            if (!validate_mission_document(next, error)) { report(window, widen(error).c_str()); return TRUE; }
            draft = std::move(next);
            fill_waves(window, draft);
            sync_wave_fields(window, draft, false);
        }
        return TRUE;
    }
    default: return FALSE;
    }
}

enum UnitField { prototype = 210, hp, speed, range, effect, cooldown, reset_prototype, unit_note };

void set_prototype_fields(HWND window, const MissionEditor& editor) {
    const auto actor = static_cast<Actor>(editor.actor);
    const auto& stats = editor.draft.stats(actor);
    const auto base = default_actor_stats(actor);
    auto set = [&](int control, int value, bool editable) {
        SetDlgItemTextW(window, control, std::to_wstring(value).c_str());
        EnableWindow(GetDlgItem(window, control), editable);
    };
    set(hp, stats.hp, true);
    set(speed, stats.speed, base.speed > 0);
    set(range, stats.range, base.range > 0);
    set(effect, stats.damage, base.damage > 0);
    set(cooldown, stats.period, base.period > 0);
    const bool evacuation = editor.draft.objective == ObjectiveMode::evacuation;
    const auto* description = actor == Actor::crawler ? L"Wheeled repair unit. Effect restores integrity."
        : actor == Actor::walker || actor == Actor::enemy_walker ?
            (evacuation ? L"Walks through flooded roads." : L"Ground combat unit.")
        : base.speed ? (evacuation ? L"Wheeled unit. Flooded roads stop it." : L"Mobile ground unit.")
        : actor == Actor::sentry ? (evacuation ? L"Fixed defence. Requires a power feed." : L"Fixed defence.")
        : L"Stationary object.";
    SetDlgItemTextW(window, unit_note, description);
}

bool read_prototype(HWND window, MissionEditor& editor) {
    const auto base = default_actor_stats(static_cast<Actor>(editor.actor));
    const auto integrity = get_number(window, hp, 1, 10000);
    const auto mobility = get_number(window, speed, base.speed > 0 ? 1 : 0, base.speed > 0 ? 128 : 0);
    const auto distance = get_number(window, range, base.range > 0 ? 1 : 0, base.range > 0 ? 24 : 0);
    const auto magnitude = get_number(window, effect, base.damage > 0 ? 1 : 0, base.damage > 0 ? 500 : 0);
    const auto interval = get_number(window, cooldown, base.period > 0 ? 1 : 0, base.period > 0 ? 1200 : 0);
    if (!integrity || !mobility || !distance || !magnitude || !interval) {
        report(window, L"Use the field ranges shown beside each editable value.");
        return false;
    }
    editor.draft.actor_stats[editor.actor] = {*integrity, *mobility, *distance, *magnitude, *interval};
    return true;
}

void initialize_units(HWND window, MissionEditor& editor) {
    SetWindowTextW(window, L"Unit workshop");
    editor.font = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    RECT bounds{0, 0, 490, 333};
    AdjustWindowRect(&bounds, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE);
    RECT owner{};
    GetWindowRect(GetParent(window), &owner);
    const int width = bounds.right - bounds.left;
    const int height = bounds.bottom - bounds.top;
    SetWindowPos(window, nullptr, owner.left + (owner.right - owner.left - width) / 2,
                 owner.top + (owner.bottom - owner.top - height) / 2, width, height, SWP_NOZORDER);
    send_label(window, L"Unit or structure", 18, 20, 140);
    auto combo = widget(window, prototype, L"COMBOBOX", L"", 158, 16, 314, 260, WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL);
    for (std::size_t i = 0; i < actor_count; ++i)
        SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(actor_name(static_cast<Actor>(i))));
    SendMessageW(combo, CB_SETCURSEL, 0, 0);
    widget(window, unit_note, L"STATIC", L"", 18, 52, 450, 23);
    const std::array fields{
        std::tuple{hp, L"Integrity", L"1–10000 points"},
        std::tuple{speed, L"Speed", L"1–128 per tick · 256 per cell"},
        std::tuple{range, L"Reach", L"1–24 cells"},
        std::tuple{effect, L"Damage or repair", L"1–500 points per action"},
        std::tuple{cooldown, L"Cooldown", L"1–1200 ticks · 20 per second"}
    };
    for (std::size_t row = 0; row < fields.size(); ++row) {
        const auto& [id, name, unit] = fields[row];
        const int y = 80 + static_cast<int>(row) * 37;
        send_label(window, name, 18, y + 3, 136);
        input(window, id, L"0", 158, y, 87);
        send_label(window, unit, 257, y + 3, 215);
    }
    widget(window, reset_prototype, L"BUTTON", L"Reset selected", 18, 286, 116, 28, WS_TABSTOP | BS_PUSHBUTTON);
    widget(window, IDOK, L"BUTTON", L"Apply", 296, 286, 82, 28, WS_TABSTOP | BS_DEFPUSHBUTTON);
    widget(window, IDCANCEL, L"BUTTON", L"Cancel", 390, 286, 82, 28, WS_TABSTOP | BS_PUSHBUTTON);
    set_prototype_fields(window, editor);
}

INT_PTR CALLBACK units_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_INITDIALOG) {
        auto* editor = reinterpret_cast<MissionEditor*>(lparam);
        SetWindowLongPtrW(window, DWLP_USER, reinterpret_cast<LONG_PTR>(editor));
        initialize_units(window, *editor);
        return TRUE;
    }
    if (message != WM_COMMAND) return FALSE;
    auto& editor = *reinterpret_cast<MissionEditor*>(GetWindowLongPtrW(window, DWLP_USER));
    switch (LOWORD(wparam)) {
    case IDOK:
        if (read_prototype(window, editor)) {
            std::string error;
            if (validate(editor.draft, error)) EndDialog(window, IDOK);
            else report(window, widen(error).c_str());
        }
        return TRUE;
    case IDCANCEL: EndDialog(window, IDCANCEL); return TRUE;
    case reset_prototype:
        editor.draft.actor_stats[editor.actor] = default_actor_stats(static_cast<Actor>(editor.actor));
        set_prototype_fields(window, editor);
        return TRUE;
    case prototype:
        if (HIWORD(wparam) == CBN_SELCHANGE) {
            const auto choice = SendDlgItemMessageW(window, prototype, CB_GETCURSEL, 0, 0);
            if (choice < 0 || static_cast<std::size_t>(choice) >= actor_count) return TRUE;
            if (!read_prototype(window, editor)) {
                SendDlgItemMessageW(window, prototype, CB_SETCURSEL, editor.actor, 0);
                return TRUE;
            }
            editor.actor = static_cast<std::size_t>(choice);
            set_prototype_fields(window, editor);
        }
        return TRUE;
    default: return FALSE;
    }
}

bool run_editor(HWND owner, Project& draft, DLGPROC procedure, bool creating = false) {
    struct alignas(DWORD) Template {
        DLGTEMPLATE dialog;
        WORD menu{}, class_id{}, title{};
    } skin{};
    skin.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
    skin.dialog.cx = 350;
    skin.dialog.cy = 255;
    MissionEditor editor{draft, nullptr, 0, creating};
    return DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &skin.dialog, owner, procedure,
                                   reinterpret_cast<LPARAM>(&editor)) == IDOK;
}

} // namespace

bool edit_mission(HWND owner, Project& draft) {
    return run_editor(owner, draft, dialog_proc);
}

bool edit_units(HWND owner, Project& draft) {
    return run_editor(owner, draft, units_proc);
}

bool edit_map_size(HWND owner, Project& draft, bool creating) {
    return run_editor(owner, draft, resize_proc, creating);
}

} // namespace sy
