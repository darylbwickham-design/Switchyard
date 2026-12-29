#include "menu.hpp"

#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
namespace fs = std::filesystem;
using namespace sy;

void require(bool ok, const char* error) {
    if (!ok) throw std::runtime_error(error);
}

struct Sandbox {
    fs::path path;
    Sandbox() {
        for (int i = 0; i < 100; ++i) {
            auto folder = fs::temp_directory_path() / ("sy-menu-test-" + std::to_string(i));
            if (fs::create_directory(folder)) {
                path = folder / "menu with spaces.symenu";
                return;
            }
        }
        throw std::runtime_error("No free menu test directory.");
    }
    ~Sandbox() {
        std::error_code ignored;
        fs::remove(path, ignored);
        fs::remove(path.parent_path(), ignored);
    }
};
void exercise() {
    Sandbox stage;
    auto menu = default_menu("Rail \"Crew\" \\ 夜");
    std::string error;
    require(validate_menu(menu, error), "Invalid initial menu");
    int page = 0;
    require(activate_menu(menu, page, 2, false) == MenuAction::single_player, "Single player route");
    require(activate_menu(menu, page, 4, false) == MenuAction::none, "Continue must be unavailable");
    require(activate_menu(menu, page, 4, true) == MenuAction::resume, "Continue route");
    require(activate_menu(menu, page, 5, false) == MenuAction::settings, "Settings route");
    require(activate_menu(menu, page, 6, false) == MenuAction::credits, "Credits route");
    require(activate_menu(menu, page, 7, false) == MenuAction::quit, "Quit route");
    require(activate_menu(menu, page, 3, false) == MenuAction::navigate && page == 1, "Screen link");
    require(activate_menu(menu, page, 2, false) == MenuAction::host, "Host route");
    require(activate_menu(menu, page, 3, false) == MenuAction::join, "Join route");
    require(activate_menu(menu, page, 4, false) == MenuAction::navigate && page == 0, "Back link");
    require(activate_menu(menu, page, -1, true) == MenuAction::none, "Out-of-bounds button");
    require(save_menu(stage.path, menu, error), "Initial save");
    auto& home = menu.screens.front();
    home.background = 0x203040;
    home.items.push_back({MenuType::text, "Top line\r\nBottom line", 60, 206});
    require(menu_hit(home, 64, 220, false) == 8, "Editor layer order");
    require(menu_hit(home, 64, 220, true) == 2, "Player button hit behind transparent label");
    require(menu_hit(home, 960, 540, true) == -1, "Out-of-bounds click");
    require(save_menu(stage.path, menu, error), "Overwrite");
    MenuDocument read;
    require(load_menu(stage.path, read, error) && menu == read, "Roundtrip");
    require(menu_screen_for(read, MenuRole::entry) == 0 && menu_screen_for(read, MenuRole::pause) == 2 &&
            menu_screen_for(read, MenuRole::debrief) == 3, "Menu role roundtrip");
    const auto before = read;
    const auto bound = bind_menu(read, {"The {mission.clock} Yard", "Departed", "9:00"});
    require(bound.screens[3].items[2].text == "Departed   ·   9:00", "Debrief did not bind authored text");
    require(before == read && read.screens[3].items[2].text.find("{mission.status}") != std::string::npos,
            "Binding mutated the authored document");
    auto versioned = read;
    versioned.screens[0].role = MenuRole::generic;
    versioned.screens[1].role = MenuRole::entry;
    require(validate_menu(versioned, error) && menu_screen_for(versioned, MenuRole::entry) == 1,
            "Authored main menu was forced to index zero");
    versioned.screens[0].role = MenuRole::entry;
    require(!validate_menu(versioned, error), "Duplicate screen roles accepted");
    auto bad = menu;
    bad.screens[0].items[3].target = 42;
    require(!save_menu(stage.path, bad, error), "Missing screen target accepted");
    require(load_menu(stage.path, read, error) && menu == read, "Failed save damaged last menu");
    bad = menu;
    bad.screens[0].items[0].width = 99999;
    require(!validate_menu(bad, error), "Oversized item accepted");
    bad = menu;
    bad.screens[0].items[0].text = "\xC0\xAF";
    require(!validate_menu(bad, error), "Invalid UTF-8 accepted");
    for (const auto* text : {"", "SYMENU 42 1", "SYMENU 1 999999", "SYMENU 1 1 screen \"A\" 000000 1",
         "SYMENU 1 1 screen \"a\" 000000 1 button \"X\" 0 0 42 42 22 ffffff 000000 unknown 0 end",
         "SYMENU 1 1 screen \"a\" 000000 1 button \"X\" 0 0 42 42 22 ffffff 000000 quit 0 end garbage"}) {
        std::ofstream(stage.path, std::ios::binary) << text;
        require(!load_menu(stage.path, read, error) && read == menu && !error.empty(),
                "Malformed file accepted or damaged active document");
    }
    std::ofstream(stage.path, std::ios::binary)
        << "SYMENU 1 1 screen \"a\" 000000 1 button \"X\" 0 0 42 42 22 ffffff 000000 quit 0 end";
    require(load_menu(stage.path, read, error) && menu_screen_for(read, MenuRole::entry) == 0 &&
            menu_screen_for(read, MenuRole::pause) == -1, "Version 1 menu lost the default entry");
}
} // namespace

int main() {
    try {
        exercise();
        std::cout << "Menu routing, text, position, layer, file and validation checks passed.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
