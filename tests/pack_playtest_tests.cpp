#include "menu.hpp"
#include "pack_playtest.hpp"
#include "sample.hpp"

#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {
using namespace sy;
namespace fs = std::filesystem;

void check(bool ok, const std::string& reason) {
    if (!ok) throw std::runtime_error(reason);
}

std::string bytes(const fs::path& f) {
    std::ifstream file(f, std::ios::binary);
    check(file.good(), "Missing test file.");
    return {std::istreambuf_iterator<char>(file), {}};
}

#ifdef _WIN32
void verify_server(const fs::path& directory) {
    const auto binary = directory / "SwitchyardServer.exe";
    auto cmd = L"\"" + binary.wstring() + L"\" --help";
    PROCESS_INFORMATION process{};
    STARTUPINFOW start{};
    start.cb = sizeof(start);
    check(CreateProcessW(binary.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                         nullptr, directory.c_str(), &start, &process) != FALSE,
          "The staged server could not launch.");
    CloseHandle(process.hThread);
    DWORD code{};
    const bool ok = WaitForSingleObject(process.hProcess, 5000) == WAIT_OBJECT_0 &&
                    GetExitCodeProcess(process.hProcess, &code) && code == 0;
    CloseHandle(process.hProcess);
    check(ok, "Server --help failed in the staged folder.");
}
#endif
} // namespace

int main(int argc, char** argv) try {
    check(argc == 1 || argc == 3, "Supply both Game.exe and SwitchyardServer.exe, or neither.");
    const auto player = fs::absolute(argv[argc == 3 ? 1 : 0]);
    const auto server = fs::absolute(argv[argc == 3 ? 2 : 0]);
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = fs::temp_directory_path() / ("Switchyard kit " + std::to_string(stamp));
    check(fs::create_directory(root), "Could not reserve a test folder.");
    auto p = make_brinehook();
    p.title = "The \"Night\" Yard";
    const auto first = root / "First kit", second = root / "Second kit", broken = root / "Broken";
    auto menu = default_menu(p.title);
    for (auto& screen : menu.screens)
        for (auto& item : screen.items)
            if (item.action == MenuAction::join) item.text = "Board train";
    SpriteBank sprites{};
    sprites[unsigned(Actor::walker)] = SpriteAtlas{{1,1,4,0,0,64}, 1, 1, {0xffee8822u}};
    std::string error;
    const auto bad = root / "bad.exe";
    std::ofstream(bad) << "oops";
    check(!stage_playtest(p, player, bad, broken, error) && !fs::exists(broken),
          "Invalid server was published.");
    auto unjoinable = menu;
    for (auto& item : unjoinable.screens[0].items)
        if (item.action == MenuAction::navigate) { item.action = MenuAction::quit; item.target = 0; }
    check(!stage_playtest(p, player, server, broken, error, &unjoinable),
          "A multiplayer kit had no path to Join.");
    check(stage_playtest(p, player, server, first, error, &menu, &sprites), error);
    check(!stage_playtest(make_brinehook(), player, server, first, error), "Overwrote published kit.");

    // Only one exporter may claim an identical destination.
    bool other_ok{};
    std::string other_error;
    std::thread other([&] {
        other_ok = stage_playtest(p, player, server, second, other_error, &menu, &sprites);
    });
    const bool this_ok = stage_playtest(p, player, server, second, error, &menu, &sprites);
    other.join();
    check(this_ok != other_ok, "Exactly one concurrent publisher should succeed.");

    const auto client = first / "client", host = first / "server";
    check(bytes(client / "game.syd") == bytes(host / "game.syd"), "Different server and player projects.");
    check(bytes(first / "README.txt").find("Board train") != std::string::npos,
          "Guide omitted the authored Join caption.");
    check(bytes(first / "playtest.json").find("\"editor_plugins\": []") != std::string::npos,
          "Missing plugin exclusion metadata.");
    check(bytes(first / "playtest.json").find("127.0.0.1") != std::string::npos,
          "Missing local bind configuration.");
    Project loaded;
    check(load_project(host / "game.syd", loaded, error) && loaded == p, "Staged project changed.");
    MenuDocument restored;
    SpriteBank restored_art{};
    check(load_menu(client / "game.symenu", restored, error) && restored == menu, "Lost menu.");
    check(load_sprites(client / "game.sysprites", restored_art, error) && sprites == restored_art,
          "Lost artwork.");
#ifdef _WIN32
    if (argc == 3) verify_server(host);
#endif
    for (const auto* name : {"playtest.json", "README.txt", "client/Game.exe", "client/game.syd",
                             "client/manifest.json", "client/Play.txt", "client/game.symenu",
                             "client/game.sysprites", "server/SwitchyardServer.exe", "server/game.syd",
                             "server/Run.txt"}) {
        check(bytes(first / name) == bytes(second / name), "Non-reproducible playtest output.");
        fs::remove(first / name);
        fs::remove(second / name);
    }
    for (const auto& kit : {first, second}) {
        fs::remove(kit / "server");
        fs::remove(kit / "client");
        fs::remove(kit);
    }
    fs::remove(bad);
    check(fs::remove(root), "Leaked staging files or unexpected bundle contents.");
    std::cout << "Playtest kits matched byte for byte. Startup data and exclusive publication passed.\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "Playtest staging failed. " << e.what() << '\n';
    return 1;
}
