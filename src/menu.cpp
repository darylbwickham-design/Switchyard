#include "menu.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string_view>
#include <utility>

namespace sy {
namespace {
namespace fs = std::filesystem;
constexpr std::array types{"title", "text", "button"};
constexpr std::array actions{"none", "single_player", "host", "join", "resume", "settings", "credits", "quit", "navigate", "return_main"};
constexpr std::array roles{"generic", "entry", "pause", "debrief"};
constexpr int byte_limit = 8 * 1024 * 1024;
bool fail(std::string& error, std::string what) {
    error = std::move(what);
    return false;
}

bool valid_text(std::string_view s, std::size_t limit, bool multiline) {
    if (s.empty() || s.size() > limit) return false;
    bool visible = false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (multiline && (c == 10 || c == 13)) continue;
        if (c < 32 || c == 127) return false;
        if (c > 32) visible = true;
        if (c <= 127) continue;
        if (c < 0xc2 || c > 0xf4) return false;
        const int count = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        if (i + count >= s.size()) return false;
        const auto next = static_cast<unsigned char>(s[i + 1]);
        if ((c == 0xe0 && next < 0xa0) || (c == 0xed && next >= 0xa0) ||
            (c == 0xf0 && next < 0x90) || (c == 0xf4 && next >= 0x90)) return false;
        for (int j = 0; j < count; ++j)
            if ((s[++i] & 0xc0) != 0x80) return false;
    }
    return visible;
}

template<std::size_t N, class T>
bool parse_tag(std::istream& in, const std::array<const char*, N>& tags, T& result) {
    std::string token;
    if (!(in >> token)) return false;
    auto where = std::find(tags.begin(), tags.end(), token);
    if (where == tags.end()) return false;
    result = static_cast<T>(where - tags.begin());
    return true;
}
bool read_string(std::istream& in, std::string& text) {
    in >> std::ws;
    return in.peek() == '"' && bool(in >> std::quoted(text));
}
bool read_color(std::istream& in, std::uint32_t& value) {
    std::string s;
    if (!(in >> s) || s.size() != 6) return false;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), value, 16);
    return r.ec == std::errc{} && r.ptr == s.data() + s.size();
}
void write_color(std::ostream& out, std::uint32_t value) {
    out << std::hex << std::setw(6) << std::setfill('0') << value << std::dec << ' ';
}
void write(std::ostream& out, const MenuDocument& doc) {
    out << "SYMENU 2 " << doc.screens.size() << '\n';
    for (const auto& s : doc.screens) {
        out << "screen " << std::quoted(s.name) << ' ';
        write_color(out, s.background);
        out << roles[static_cast<std::size_t>(s.role)] << ' ' << s.items.size() << '\n';
        for (const auto& item : s.items) {
            out << types[static_cast<int>(item.type)] << ' ' << std::quoted(item.text) << ' '
                << item.x << ' ' << item.y << ' ' << item.width << ' ' << item.height << ' '
                << item.font_size << ' ';
            write_color(out, item.ink);
            write_color(out, item.fill);
            out << actions[static_cast<int>(item.action)] << ' ' << item.target << '\n';
        }
    }
    out << "end\n";
}
} // namespace

MenuDocument default_menu(std::string title) {
    MenuDocument doc;
    auto create = [&](std::string name) -> MenuScreen& {
        auto& s = doc.screens.emplace_back();
        s.name = std::move(name);
        s.items.push_back({MenuType::title, title, 60, 39, 840, 95, 58, 0xffdf99});
        s.items.push_back({MenuType::text, s.name, 63, 142, 840, 33, 22, 0x9dcfca});
        return s;
    };
    auto add = [](MenuScreen& s, int x, int y, std::string label, MenuAction action, int target = 0) {
        s.items.push_back({MenuType::button, std::move(label), x, y, 396, 68, 21, 0xf0faf6,
                           s.items.size() == 2 ? 0x27716cU : 0x203d51U, action, target});
    };
    auto& home = create("Main menu");
    home.role = MenuRole::entry;
    add(home, 60, 206, "Single player", MenuAction::single_player);
    add(home, 496, 206, "Multiplayer", MenuAction::navigate, 1);
    add(home, 60, 300, "Continue", MenuAction::resume);
    add(home, 496, 300, "Settings", MenuAction::settings);
    add(home, 60, 394, "Credits", MenuAction::credits);
    add(home, 496, 394, "Quit", MenuAction::quit);
    auto& network = create("Multiplayer");
    add(network, 60, 206, "Host game", MenuAction::host);
    add(network, 496, 206, "Join game", MenuAction::join);
    add(network, 60, 394, "Back", MenuAction::navigate, 0);
    auto& pause = create("Paused");
    pause.role = MenuRole::pause;
    add(pause, 60, 206, "Resume", MenuAction::resume);
    add(pause, 496, 206, "Restart mission", MenuAction::single_player);
    add(pause, 60, 300, "Main menu", MenuAction::return_main);
    auto& debrief = create("Mission debrief");
    debrief.role = MenuRole::debrief;
    debrief.items.push_back({MenuType::text, "{mission.status}   ·   {mission.clock}", 60, 210, 840, 46, 26, 0xf0faf6});
    add(debrief, 60, 300, "Replay mission", MenuAction::single_player);
    add(debrief, 496, 300, "Main menu", MenuAction::return_main);
    return doc;
}

bool can_start_game(const MenuDocument& menu) {
    std::vector<int> pending{menu_screen_for(menu, MenuRole::entry)};
    std::vector<bool> visited(menu.screens.size());
    while (!pending.empty()) {
        const auto page = pending.back();
        pending.pop_back();
        if (page < 0 || std::size_t(page) >= menu.screens.size() || visited[page]) continue;
        visited[page] = true;
        for (const auto& item : menu.screens[page].items) {
            if (item.action == MenuAction::single_player) return true;
            if (item.action == MenuAction::navigate) pending.push_back(item.target);
        }
    }
    return false;
}

bool validate_menu(const MenuDocument& doc, std::string& error) {
    error.clear();
    if (doc.screens.empty() || doc.screens.size() > max_menu_screens)
        return fail(error, "Use 1 to 32 screens.");
    std::array<bool, roles.size()> assigned{};
    for (std::size_t i = 0; i < doc.screens.size(); ++i) {
        const auto& s = doc.screens[i];
        const auto role = static_cast<std::size_t>(s.role);
        if (role >= roles.size() || (role != 0 && assigned[role]))
            return fail(error, "Entry, Pause and Debrief can each be assigned to one screen.");
        assigned[role] = true;
        if (!valid_text(s.name, 128, false) || s.background > 0xffffff)
            return fail(error, "Give each screen a name up to 128 UTF-8 bytes and a valid background.");
        for (std::size_t j = 0; j < i; ++j)
            if (doc.screens[j].name == s.name) return fail(error, "Duplicate screen name: " + s.name);
        if (s.items.empty() || s.items.size() > max_menu_items)
            return fail(error, s.name + " needs between 1 and 128 items.");
        for (const auto& e : s.items) {
            if (static_cast<std::size_t>(e.type) >= types.size() || static_cast<std::size_t>(e.action) >= actions.size())
                return fail(error, s.name + " uses an unknown item or action.");
            if (!valid_text(e.text, 1024, e.type == MenuType::text))
                return fail(error, s.name + " contains a blank, invalid or oversized caption (1024 UTF-8 bytes maximum).");
            if (e.x < 0 || e.y < 0 || e.width < 8 || e.height < 8 || e.x > menu_width - e.width ||
                e.y > menu_height - e.height || e.font_size < 8 || e.font_size > 128 ||
                e.ink > 0xffffff || e.fill > 0xffffff)
                return fail(error, s.name + " contains an invalid colour, font or off-canvas rectangle.");
            if ((e.type != MenuType::button && e.action != MenuAction::none) ||
                (e.action == MenuAction::navigate ? (e.target < 0 || e.target >= int(doc.screens.size())) : e.target != 0))
                return fail(error, s.name + " contains an invalid action or destination.");
        }
    }
    return true;
}

bool load_menu(const fs::path& file, MenuDocument& result, std::string& error) {
    std::ifstream input(file, std::ios::binary | std::ios::ate);
    auto size = input.tellg();
    if (size < 0 || size > byte_limit) return fail(error, "Cannot open menu or file exceeds 8 MB.");
    std::string bytes(static_cast<std::size_t>(size), '\0');
    if (!input.seekg(0).read(bytes.data(), static_cast<std::streamsize>(size)))
        return fail(error, "Could not read the menu.");
    std::istringstream in(std::move(bytes));
    in.imbue(std::locale::classic());
    MenuDocument doc;
    std::string tag;
    int version{}, count{};
    if (!(in >> tag >> version >> count) || tag != "SYMENU" || (version != 1 && version != 2) || count < 1 || count > max_menu_screens)
        return fail(error, "Expected SYMENU version 1 or 2 and a valid screen count.");
    for (int i = 0; i < count; ++i) {
        auto& s = doc.screens.emplace_back();
        int n{};
        if (!(in >> tag) || tag != "screen" || !read_string(in, s.name) || !read_color(in, s.background) ||
            (version == 2 && !parse_tag(in, roles, s.role)) || !(in >> n) || n < 1 || n > max_menu_items)
            return fail(error, "Invalid menu screen record.");
        for (int j = 0; j < n; ++j) {
            auto& e = s.items.emplace_back();
            if (!parse_tag(in, types, e.type) || !read_string(in, e.text) ||
                !(in >> e.x >> e.y >> e.width >> e.height >> e.font_size) ||
                !read_color(in, e.ink) || !read_color(in, e.fill) ||
                !parse_tag(in, actions, e.action) || !(in >> e.target))
                return fail(error, "Invalid item " + std::to_string(j + 1) + " on screen " + std::to_string(i + 1));
        }
    }
    if (!(in >> tag) || tag != "end" || !(in >> std::ws).eof()) return fail(error, "Invalid end of menu.");
    if (!validate_menu(doc, error)) return false;
    result = std::move(doc);
    return true;
}

bool save_menu(const fs::path& file, const MenuDocument& doc, std::string& error) {
    if (!validate_menu(doc, error)) return false;
    if (file.filename().empty()) return fail(error, "Choose a menu filename.");
    std::error_code ec;
    auto parent = file.parent_path();
    if (!parent.empty()) fs::create_directories(parent, ec);
    if (ec) return fail(error, "Cannot create the menu directory.");
    for (int index = 0; index < 64; ++index) {
        auto stage = parent / (".sy-menu-" + std::to_string(index));
        if (stage == file || !fs::create_directory(stage, ec)) continue;
        const auto temp = stage / "draft.symenu";
        std::ofstream out(temp, std::ios::binary);
        out.imbue(std::locale::classic());
        write(out, doc);
        out.close();
        MenuDocument checked;
        bool ok = out.good() && load_menu(temp, checked, error) && checked == doc;
        if (ok) {
            fs::rename(temp, file, ec);
            ok = !ec;
        }
        if (!ok) fs::remove(temp, ec);
        fs::remove(stage, ec);
        return ok || fail(error, "Could not verify or replace the menu. " + error);
    }
    return fail(error, "Cannot create a staging directory for the menu.");
}

MenuAction activate_menu(const MenuDocument& doc, int& screen, int item, bool can_continue) {
    if (screen < 0 || screen >= int(doc.screens.size())) return MenuAction::none;
    const auto& items = doc.screens[screen].items;
    if (item < 0 || item >= int(items.size())) return MenuAction::none;
    const auto& e = items[item];
    if (e.type != MenuType::button || (e.action == MenuAction::resume && !can_continue)) return MenuAction::none;
    if (e.action == MenuAction::navigate) {
        if (e.target < 0 || e.target >= int(doc.screens.size())) return MenuAction::none;
        screen = e.target;
    }
    return e.action;
}

int menu_hit(const MenuScreen& s, int x, int y, bool buttons_only) {
    for (int i = int(s.items.size()) - 1; i >= 0; --i) {
        const auto& e = s.items[i];
        if (buttons_only && e.type != MenuType::button) continue;
        if (x >= e.x && x < e.x + e.width && y >= e.y && y < e.y + e.height) return i;
    }
    return -1;
}

int menu_screen_for(const MenuDocument& doc, MenuRole role) {
    if (role == MenuRole::generic) return -1;
    for (std::size_t i = 0; i < doc.screens.size(); ++i)
        if (doc.screens[i].role == role) return static_cast<int>(i);
    return role == MenuRole::entry && !doc.screens.empty() ? 0 : -1;
}

MenuDocument bind_menu(const MenuDocument& source, const MenuText& data) {
    const std::array values{std::pair{std::string_view{"{game.title}"}, data.game_title},
                            std::pair{std::string_view{"{mission.status}"}, data.mission_status},
                            std::pair{std::string_view{"{mission.clock}"}, data.mission_clock}};
    MenuDocument bound = source;
    for (auto& screen : bound.screens) {
        for (auto& item : screen.items) {
            const auto original = std::move(item.text);
            item.text.clear();
            for (std::size_t i = 0; i < original.size();) {
                const auto rest = std::string_view(original).substr(i);
                const auto where = std::find_if(values.begin(), values.end(),
                    [&](const auto& rule) { return !rule.second.empty() && rest.starts_with(rule.first); });
                if (where == values.end()) item.text.push_back(original[i++]);
                else {
                    item.text.append(where->second);
                    i += where->first.size();
                }
            }
        }
    }
    return bound;
}
} // namespace sy
