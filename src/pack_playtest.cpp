#include "pack_playtest.hpp"

#include "menu.hpp"
#include "publish_win.hpp"
#include "sim.hpp"
#include "zip.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iomanip>
#include <locale>
#include <queue>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#endif

namespace sy {
namespace fs = std::filesystem;
namespace {

bool fail(std::string& error, std::string message) {
    error = std::move(message);
    return false;
}

// Follow authored navigation links so the printed route also works when
// creators rename buttons or change the layout. validate_menu checks indices.
std::string join_route(const MenuDocument& menu) {
    std::queue<std::size_t> todo;
    std::vector<bool> seen(menu.screens.size());
    std::vector<std::string> paths(menu.screens.size());
    const auto entry = menu_screen_for(menu, MenuRole::entry);
    if (entry < 0) return {};
    seen[static_cast<std::size_t>(entry)] = true;
    todo.push(static_cast<std::size_t>(entry));
    while (!todo.empty()) {
        const auto n = todo.front();
        todo.pop();
        for (const auto& item : menu.screens[n].items) {
            if (item.action == MenuAction::join) return paths[n] + item.text;
            if (item.action != MenuAction::navigate || seen[item.target]) continue;
            paths[item.target] = paths[n] + item.text + " > ";
            seen[item.target] = true;
            todo.push(item.target);
        }
    }
    return {};
}

struct KitFolder {
    fs::path path;

    bool create(const fs::path& dest, std::string& error) {
        if (dest.filename().empty() || dest.filename() == "." || dest.filename() == "..")
            return fail(error, "Choose a new playtest folder.");
        std::error_code ec;
        if (fs::exists(dest, ec) || ec) return fail(error, "Playtest destination must be new.");
        const auto parent = dest.parent_path();
        if (!parent.empty()) fs::create_directories(parent, ec);
        if (ec) return fail(error, "Cannot create playtest parent folder. " + ec.message());
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        for (int attempt = 0; attempt < 32; ++attempt) {
            auto candidate = parent / (".sy-kit-" + std::to_string(stamp) + "-" + std::to_string(attempt));
            if (candidate == dest) continue;
            // Claim the private directory in one operation, then populate it.
            if (fs::create_directory(candidate, ec)) {
                path = std::move(candidate);
                return true;
            }
            if (ec && ec != std::errc::file_exists) break;
        }
        return fail(error, "Could not reserve a private playtest staging directory.");
    }

    bool commit(const fs::path& dest, std::string& error) {
        // Never replace a folder another exporter claimed while we were copying.
        std::error_code ec;
#ifdef _WIN32
        ec = detail::publish_new(path, dest);
#elif defined(__linux__) && defined(RENAME_NOREPLACE)
        if (renameat2(AT_FDCWD, path.c_str(), AT_FDCWD, dest.c_str(), RENAME_NOREPLACE))
            ec = {errno, std::generic_category()};
#else
        if (fs::exists(dest, ec) || ec) return fail(error, "The destination is no longer free.");
        fs::rename(path, dest, ec);
#endif
        if (ec) return fail(error, "Could not finalize playtest folder. " + ec.message());
        path.clear();
        return true;
    }

    ~KitFolder() {
        if (path.empty()) return;
        std::error_code ignored;
        for (auto* name : detail::release_files) fs::remove(path / "client" / name, ignored);
        for (auto* name : {"SwitchyardServer.exe", "game.syd", "Run.txt"})
            fs::remove(path / "server" / name, ignored);
        for (auto* name : {"client", "server", "playtest.json", "README.txt"})
            fs::remove(path / name, ignored);
        fs::remove(path, ignored);
    }
};

bool instructions(const Project& p, const fs::path& dir, const std::string& route,
                  int capacity, std::string& error) {
    // The metadata describes the command line. The server itself accepts CLI
    // arguments, so editing the manifest alone never enables a network bind.
    std::ofstream json(dir / "playtest.json", std::ios::binary);
    json.imbue(std::locale::classic());
    json << "{\n"
         << "  \"format\": \"switchyard-playtest\",\n"
         << "  \"version\": 1,\n"
         << "  \"platform\": \"windows-x64\",\n"
         << "  \"title\": " << std::quoted(p.title) << ",\n"
         << "  \"objective\": \"" << objective_code(p.objective) << "\",\n"
         << (p.mission ? "  \"authored_mission\": true,\n" : "")
         << "  \"map_width\": " << p.width << ",\n"
         << "  \"map_height\": " << p.height << ",\n"
         << "  \"initial_checksum\": " << Session(p).state_checksum() << ",\n"
         << "  \"client\": {\"role\": \"guest\", \"executable\": \"client/Game.exe\", "
            "\"project\": \"client/game.syd\", \"manifest\": \"client/manifest.json\"},\n"
         << "  \"server\": {\"role\": \"authoritative_host\", "
            "\"executable\": \"server/SwitchyardServer.exe\", \"project\": \"server/game.syd\",\n"
         << "    \"working_directory\": \"server\", "
            "\"arguments\": [\"game.syd\", \"--players\", \"2\", \"--auto-host\"]},\n"
         << "  \"network\": {\"protocol\": 1, \"transport\": \"tcp\", "
            "\"bind\": \"127.0.0.1\", \"port\": 24970, \"max_players\": " << capacity << "},\n"
         << "  \"editor_plugins\": []\n}\n";
    json.close();
    if (!json) return fail(error, "Could not write the playtest manifest.");

    std::ofstream readme(dir / "README.txt", std::ios::binary);
    readme << p.title << "   /   Local co-op playtest\r\n\r\n"
           << "1. Open PowerShell in this folder and run\r\n"
           << "   .\\server\\SwitchyardServer.exe .\\server\\game.syd --players 2 --auto-host\r\n\r\n"
           << "2. Open client\\Game.exe on this PC. Choose " << route << ".\r\n"
           << "   Once connected, select Multiplayer room > Ready up within 60 seconds.\r\n\r\n"
           << "3. The server starts the match. Your role shows the unit you control.\r\n"
           << "   Left-click to select it and right-click a destination or target.\r\n"
           << "   See client\\Play.txt for mission details."
           << (p.objective == ObjectiveMode::evacuation ? " The server handles power." : "")
           << "\r\n\r\n"
           << "The server counts as one player. It runs on 127.0.0.1 port 24970.\r\n";
    if (capacity == 3)
        readme << "For two guests, use --players 3 and open the client twice before readying up.\r\n";
    readme << "Press Ctrl+C in the server console to stop. Leaving ends the match.\r\n"
           << "Restart the server to replay. Keep both copies of game.syd identical.\r\n"
           << "Editor plugins are excluded. No login, encryption or public matchmaking is provided.\r\n";
    readme.close();
    if (!readme) return fail(error, "Could not write README.txt.");

    std::ofstream run(dir / "server" / "Run.txt", std::ios::binary);
    run << "From PowerShell in this server folder, run\r\n"
        << ".\\SwitchyardServer.exe .\\game.syd --players 2 --auto-host\r\n\r\n"
        << "The host occupies the first slot. Wait for a local client to join and ready up.\r\n"
        << "For options run .\\SwitchyardServer.exe --help. Press Ctrl+C to stop.\r\n"
        << "The client and server must use the same game.syd and compatible builds.\r\n";
    run.close();
    return run.good() || fail(error, "Could not write the server instructions.");
}

} // namespace

bool stage_playtest(const Project& p, const fs::path& player, const fs::path& server,
                    const fs::path& dest, std::string& error, const MenuDocument* menu,
                    const SpriteBank* sprites, const SceneLook* look) {
    if (!validate(p, error) || (menu && !validate_menu(*menu, error))) return false;
    if (p.skirmish) return fail(error, "Base-building skirmishes currently run in single player.");
    const auto route = menu ? join_route(*menu) : join_route(default_menu(p.title));
    if (route.empty()) return fail(error, "Connect a Join button to the main menu for this playtest.");
    const auto allies = std::count_if(p.placements.begin(), p.placements.end(), [](const Placement& a) {
        return a.kind == Actor::walker || a.kind == Actor::crawler || a.kind == Actor::scout;
    });
    if (allies < 2) return fail(error, "A playtest needs a mobile unit for both host and guest.");
    std::error_code ec;
    if (!fs::is_regular_file(server, ec)) return fail(error, "Cannot find SwitchyardServer.exe.");
    KitFolder kit;
    if (!kit.create(dest, error)) return false;
    const auto client = kit.path / "client";
    const auto host = kit.path / "server";
    if (!export_game(p, player, client, error, menu, sprites, look)) return false;
    if (!fs::create_directory(host, ec) ||
        !fs::copy_file(server, host / "SwitchyardServer.exe", ec) ||
        !fs::copy_file(client / "game.syd", host / "game.syd", ec))
        return fail(error, "Could not stage server files. " + ec.message());
    {
        std::ifstream binary(host / "SwitchyardServer.exe", std::ios::binary);
        if (binary.get() != 'M' || binary.get() != 'Z')
            return fail(error, "Expected a Windows server executable.");
    }
    Project check;
    if (!load_project(host / "game.syd", check, error)) return false;
    if (check != p) return fail(error, "The server mission differs from the client.");
    return instructions(p, kit.path, route, allies >= 3 ? 3 : 2, error) && kit.commit(dest, error);
}

} // namespace sy
