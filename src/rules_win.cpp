#include "rules_win.hpp"

#include "rule_workbench.hpp"
#include "rule_plugin_host.hpp"

#include <algorithm>
#include <commdlg.h>
#include <sstream>
#include <string>

namespace sy {
namespace {

enum Widget { source = 310, output, extraction, territory, open_rule, save_rule,
              validate_rule, run_rule, undo_rule, redo_rule, load_provider };

struct Editor {
    rules::Workbench workbench{rules::examples::extraction()};
    RulePluginHost providers;
    std::filesystem::path file;
    std::filesystem::path saved_file;
};

std::wstring to_wide(std::string_view input) {
    const int length = MultiByteToWideChar(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), nullptr, 0);
    std::wstring result(static_cast<std::size_t>(length), L'\0');
    if (length) MultiByteToWideChar(CP_UTF8, 0, input.data(), static_cast<int>(input.size()), result.data(), length);
    return result;
}

std::wstring win_lines(std::string_view input) {
    auto output = to_wide(input);
    for (std::size_t pos = 0; (pos = output.find(L'\n', pos)) != std::wstring::npos; ++pos) {
        if (pos == 0 || output[pos - 1] != L'\r') output.insert(pos++, 1, L'\r');
    }
    return output;
}

std::string read_text(HWND window, int id) {
    const auto field = GetDlgItem(window, id);
    std::wstring input(static_cast<std::size_t>(GetWindowTextLengthW(field)) + 1, L'\0');
    input.resize(static_cast<std::size_t>(GetWindowTextW(field, input.data(), static_cast<int>(input.size()))));
    const auto length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, input.data(), static_cast<int>(input.size()),
                                           nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(length), '\0');
    if (length) WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, input.data(), static_cast<int>(input.size()),
                                    result.data(), length, nullptr, nullptr);
    return result;
}

void say(HWND window, std::string_view note) {
    SetDlgItemTextW(window, output, win_lines(note).c_str());
}

HWND place(HWND window, const wchar_t* type, const wchar_t* text, int id, RECT r, DWORD style, DWORD ex = 0) {
    HWND control = CreateWindowExW(ex, type, text, WS_CHILD | WS_VISIBLE | style,
        r.left, r.top, r.right - r.left, r.bottom - r.top, window,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
    const auto font = GetStockObject(type[0] == L'E' ? ANSI_FIXED_FONT : DEFAULT_GUI_FONT);
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    return control;
}

void present(HWND window, const Editor& editor) {
    SetDlgItemTextW(window, source, win_lines(editor.workbench.source()).c_str());
}

void start_editor(HWND window, Editor& editor) {
    SetWindowTextW(window, L"Rule workbench");
    RECT owner{};
    GetWindowRect(GetParent(window), &owner);
    constexpr int width = 954, height = 629;
    SetWindowPos(window, nullptr, owner.left + (owner.right - owner.left - width) / 2,
                 owner.top + (owner.bottom - owner.top - height) / 2, width, height, SWP_NOZORDER);
    int x = 12;
    for (const auto& [id, label] : std::initializer_list<std::pair<int, const wchar_t*>>{
             {extraction, L"Extraction"}, {territory, L"Territory"}, {open_rule, L"Open…"},
             {save_rule, L"Save…"}, {validate_rule, L"Validate"}, {run_rule, L"Run fixture"},
             {undo_rule, L"Undo applied"}, {redo_rule, L"Redo applied"}, {IDCANCEL, L"Close"}}) {
        place(window, L"BUTTON", label, id, {x, 12, x + 96, 40}, WS_TABSTOP | BS_PUSHBUTTON);
        x += 103;
    }
    place(window, L"STATIC", L"Rule source", 0, {12, 53, 250, 75}, 0);
    const auto control = place(window, L"EDIT", L"", source, {12, 78, 929, 432},
              WS_TABSTOP | WS_VSCROLL | WS_HSCROLL | ES_AUTOHSCROLL | ES_AUTOVSCROLL |
              ES_MULTILINE | ES_WANTRETURN, WS_EX_CLIENTEDGE);
    SendMessageW(control, EM_SETLIMITTEXT, 64000, 0);
    place(window, L"STATIC", L"Validation and fixture results", 0, {12, 442, 350, 463}, 0);
    place(window, L"BUTTON", L"Load predicate DLL...", load_provider, {749, 438, 929, 463}, WS_TABSTOP | BS_PUSHBUTTON);
    place(window, L"EDIT", L"", output, {12, 467, 929, 577},
          WS_TABSTOP | WS_VSCROLL | ES_AUTOVSCROLL | ES_MULTILINE | ES_READONLY, WS_EX_CLIENTEDGE);
    present(window, editor);
    say(window, "Choose a sample, edit rules, validate and run a fixture. Validated edits can be undone.");
}

bool apply(HWND window, Editor& editor) {
    std::string error;
    if (!editor.workbench.apply(read_text(window, source), error)) {
        say(window, error);
        return false;
    }
    return true;
}

void rule_dialog(HWND window, Editor& editor, bool save) {
    if (save && !apply(window, editor)) return;
    wchar_t path[4096]{};
    if (!editor.file.empty()) wcsncpy_s(path, editor.file.c_str(), _TRUNCATE);
    else if (save) wcscpy_s(path, L"Campaign.syrules");
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = window;
    dialog.lpstrFilter = L"Switchyard rules (*.syrules)\0*.syrules\0";
    dialog.lpstrFile = path;
    dialog.nMaxFile = static_cast<DWORD>(std::size(path));
    dialog.lpstrDefExt = L"syrules";
    dialog.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    if (!(save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog))) return;
    std::string error;
    if (!(save ? editor.workbench.save(path, error) : editor.workbench.open(path, error))) {
        say(window, error);
        return;
    }
    editor.file = path;
    if (save) editor.saved_file = path;
    present(window, editor);
    say(window, save ? "Rule program saved." : "Rule program opened.");
}

std::string fixture_report(rules::Engine& game) {
    std::ostringstream log;
    int significant_events = 0;
    for (int tick = 0; tick < 12'000 && !game.state().completion; ++tick) {
        rules::Inputs in;
        for (const auto& [id, value] : game.program().signals) {
            const bool active = id.value == 1 ? true : id.value == 2 ? tick < 1200 || tick >= 1900 : value;
            in.signals.emplace(id, active);
        }
        for (const auto& region : game.program().regions)
            if (!game.program().players.empty())
                in.occupancy[{region, *game.program().players.begin()}] = 1;
        for (const auto& effect : game.step(in)) {
            if (std::holds_alternative<rules::AddCounter>(effect.action)) continue;
            if (++significant_events > 80) continue;
            const auto row = std::find_if(game.program().milestones.begin(), game.program().milestones.end(),
                [&](const rules::Milestone& step) { return step.id == effect.source; });
            log << "Tick " << effect.tick << " — "
                << (row == game.program().milestones.end() ? "Milestone" : row->label) << '\n';
        }
    }
    log << "Fixture stopped at tick " << game.state().tick << ". ";
    if (game.state().completion)
        log << "Winner: player " << game.state().completion->winner.value << ".";
    else log << "No outcome with this input fixture.";
    return log.str();
}

void run_fixture(HWND window, Editor& editor) {
    if (!apply(window, editor)) return;
    try {
        rules::ExternalPredicate provider;
        if (!editor.providers.predicates().empty()) {
            provider = [&](std::string_view id, std::span<const int> args, const rules::State& state) {
                return editor.providers.evaluate(id, args, state);
            };
        }
        rules::Engine game(editor.workbench.program(), std::move(provider));
        say(window, fixture_report(game));
    } catch (const std::exception& error) {
        say(window, error.what());
    }
}

void prompt_provider(HWND window, Editor& editor) {
    wchar_t path[4096]{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = window;
    dialog.lpstrTitle = L"Load a trusted gameplay predicate plugin";
    dialog.lpstrFilter = L"Native gameplay predicate plugin (*.dll)\0*.dll\0";
    dialog.lpstrFile = path;
    dialog.nMaxFile = static_cast<DWORD>(std::size(path));
    dialog.Flags = OFN_NOCHANGEDIR | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&dialog)) return;
    std::string error;
    if (!editor.providers.load(path, error)) {
        say(window, error);
        return;
    }
    std::string report = "Available native conditions:\n";
    for (const auto& name : editor.providers.predicates()) report += name + "\n";
    say(window, report);
}

INT_PTR CALLBACK dispatch(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_INITDIALOG) {
        auto* editor = reinterpret_cast<Editor*>(lparam);
        SetWindowLongPtrW(window, DWLP_USER, reinterpret_cast<LONG_PTR>(editor));
        start_editor(window, *editor);
        return TRUE;
    }
    if (message != WM_COMMAND) return FALSE;
    auto& editor = *reinterpret_cast<Editor*>(GetWindowLongPtrW(window, DWLP_USER));
    switch (LOWORD(wparam)) {
    case IDCANCEL: EndDialog(window, IDCANCEL); break;
    case extraction:
    case territory: {
        const auto text = LOWORD(wparam) == extraction ? rules::examples::extraction() : rules::examples::territory();
        SetDlgItemTextW(window, source, win_lines(text).c_str());
        editor.file.clear();
        apply(window, editor);
        say(window, "Sample loaded. Run its fixture or adapt the logic.");
        break;
    }
    case open_rule: rule_dialog(window, editor, false); break;
    case save_rule: rule_dialog(window, editor, true); break;
    case validate_rule: if (apply(window, editor)) say(window, "Valid rule program."); break;
    case run_rule: run_fixture(window, editor); break;
    case load_provider: prompt_provider(window, editor); break;
    case undo_rule: if (editor.workbench.undo()) present(window, editor); break;
    case redo_rule: if (editor.workbench.redo()) present(window, editor); break;
    default: return FALSE;
    }
    return TRUE;
}
} // namespace

bool edit_rule_program(HWND owner, std::filesystem::path& file) {
    struct alignas(DWORD) Template {
        DLGTEMPLATE dialog;
        WORD menu{}, class_id{}, title{};
    } window{};
    window.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
    window.dialog.cx = 400;
    window.dialog.cy = 340;
    Editor editor;
    if (!file.empty()) {
        std::string error;
        if (!editor.workbench.open(file, error)) {
            MessageBoxW(owner, to_wide(error).c_str(), L"Cannot open rule program", MB_OK | MB_ICONERROR);
            return false;
        }
        editor.file = file;
    }
    DialogBoxIndirectParamW(GetModuleHandleW(nullptr), &window.dialog, owner, dispatch, reinterpret_cast<LPARAM>(&editor));
    if (editor.saved_file.empty()) return false;
    file = std::move(editor.saved_file);
    return true;
}

void show_rule_workbench(HWND owner) {
    std::filesystem::path file;
    edit_rule_program(owner, file);
}
} // namespace sy
